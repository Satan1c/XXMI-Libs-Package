#include "../IniHandler.h"
#include "../../../Script/Ini/IniSettings.h"
#include "../../../Script/Ini/IniSectionRules.h"
#include "../../../Script/Ini/FilterSectionParse.h"
#include "../../../Script/Ini/ResourceSectionParse.h"
#include "../../../Script/Host/IniHost.h"
#include "../../../Core/Sound/SoundValues.h"

#include <algorithm>
#include <string>
#include <memory>

#include "Core/Logging/log.h"
#include "../globals.h"
#include "../Commands/CommandList.h"
#include "../../../Platform/Windows/Sound/SoundEngine.h"
#include "Platform/Windows/Profiling/ScopedPhaseTimer.h"

#include <vector>
#include <cwctype>
#include <map>

#include "IniShared.h"
#include "ResourceSections.h"

static void ParseUavCounterKey(const wchar_t* section_name, CustomResource* custom_resource)
{
	int value = GetIniInt(section_name, L"uav_counter", -1, nullptr);

	if (!xxmi::ParseUavCounter(value, &custom_resource->uav_counter))
		IniWarningW(L"Invalid uav_counter: %d (use 0 or more, or -1 to leave the count alone)\n - [%ls]\n", value, section_name);
}

// If this section was not in the main d3dx.ini,
// look for a file relative to the config it came from first,
// then try relative to the 3DMigoto directory:
static wstring resolve_section_filename(const wchar_t* section_name, const wchar_t* filename)
{
	wstring namespace_path;
	get_namespaced_section_path(section_name, &namespace_path);

	bool found = false;
	wchar_t path[MAX_PATH];

	if (!namespace_path.empty()) {
		GetModuleFileName(migoto_handle, path, MAX_PATH);
		wcsrchr(path, L'\\')[1] = 0;
		wcscat(path, namespace_path.c_str());
		wcscat(path, filename);

		if (GetFileAttributes(path) != INVALID_FILE_ATTRIBUTES)
			found = true;
	}

	if (!found) {
		GetModuleFileName(migoto_handle, path, MAX_PATH);
		wcsrchr(path, L'\\')[1] = 0;
		wcscat(path, filename);
	}

	return path;
}

static CustomResource* ParseResourceSection(const wchar_t* section_name, const wchar_t* resource_id_suffix)
{
	AccumulatedPhaseTimer::Slice slice(reload_sub_timers.resource_parse);
	const wstring resource_id = xxmi::ResourceSectionId(section_name, resource_id_suffix);

	// Empty Resource sections still declare a resource, even with no data or filename.
	CustomResource *custom_resource = &customResources[resource_id];
	custom_resource->name = resource_id;
	custom_resource->pool_index = -2;

	xxmi::DxgiFormatCode runtime_format = static_cast<xxmi::DxgiFormatCode>(custom_resource->format);
	xxmi::ParseResourceSectionDesc(section_name, custom_resource->ini_desc, custom_resource->uav_counter,
		runtime_format,
		[](const wchar_t *section, const wchar_t *filename) {
			AccumulatedPhaseTimer::Slice lookup_slice(reload_sub_timers.resource_file_lookup);
			return resolve_section_filename(section, filename);
		},
		[](wchar_t *option) { LogOverlayW(LOG_WARNING, L"WARNING: Unknown option: %s\n", option); },
		[](const std::string &message) { IniWarning("%s", message.c_str()); });
	custom_resource->format = static_cast<DXGI_FORMAT>(runtime_format);

	return custom_resource;
}

static CustomResourcePool* ParseResourcePoolSection(const wchar_t* section_name)
{
	int pool_size = GetIniInt(section_name, L"pool_size", 1, nullptr);

	if (pool_size < 1)
		return nullptr;

	wstring pool_id = section_name;
	std::transform(pool_id.begin(), pool_id.end(), pool_id.begin(), ::towlower);

	CustomResourcePool* pool = &customResourcePools[pool_id];

	pool->name = pool_id;

	pool->index_type = GetIniEnumClass(section_name, L"pool_index_type", PoolIndexType::RING, nullptr, PoolIndexTypeNames);
	pool->lazy_initialization = GetIniBool(section_name, L"pool_lazy_initialization", true, nullptr);
	pool->element_type_switch_reset = GetIniBool(section_name, L"pool_element_type_switch_reset", true, nullptr);
	pool->allocate_slot_on_missing = GetIniBool(section_name, L"pool_allocate_slot_on_missing", false, nullptr);
	
	int expiration_timeout_frames = GetIniInt(section_name, L"pool_expiration_timeout_frames", -1, nullptr);
	if (expiration_timeout_frames >= 0)
		pool->expiration_timeout_frames = (unsigned)expiration_timeout_frames;
	pool->reset_expired_elements = GetIniBool(section_name, L"pool_expiration_reset_elements", true, nullptr);
	pool->read_refreshes_expiration = GetIniBool(section_name, L"pool_expiration_refresh_on_read", false, nullptr);
	
	int spatial_radius = GetIniInt(section_name, L"pool_spatial_radius", 1, nullptr);
	if (spatial_radius < 1) {
		IniWarningW(L"Specified spatial radius \"%d\" is below minimum \"1\".\n - [%ls]\n", spatial_radius, pool->name.c_str());
		spatial_radius = 1;
	}
	pool->spatial_radius = spatial_radius;

	pool->resource_template = ParseResourceSection(section_name, L"template");

	pool->resource_template->pool = pool;
	pool->resource_template->pool_index = -1;

	bool persist_variables = GetIniBool(section_name, L"pool_persist_variables", false, nullptr);
	if (persist_variables && pool->index_type != PoolIndexType::RING) {
		persist_variables = false;
		IniWarningW(L"Pool variables persistence is not supported for \"%ls\" index type (\"ring\" index only feature).\n - [%ls]\n",
			lookup_enum_name(PoolIndexTypeNames, pool->index_type), pool->name.c_str());
	}

	pool->variable_template = std::make_unique<CommandListVariable> (
		pool_id + L"_template",
		GetIniFloat(section_name, L"pool_variable_default_value", 0, nullptr),
		persist_variables ? VariableFlags::PERSIST : VariableFlags::NONE
	);

	pool->Initialize(pool_size);

	return pool;
}

// An ini value the audio engine would reject is clamped with a warning,
// not quietly: a sound at a speed nobody asked for is hard to explain.
static float GetClampedIniFloat(const wchar_t *section, const wchar_t *key,
		float def, float low, float high)
{
	xxmi::core::ClampedSoundValue result = xxmi::core::clamp_sound_value(
			GetIniFloat(section, key, def, nullptr), def, low, high);

	if (result.clamp == xxmi::core::SoundClamp::NOT_A_NUMBER)
		IniWarningW(L"  %ls is not a number, using %g\n", key, def);
	else if (result.clamp == xxmi::core::SoundClamp::CLAMPED)
		IniWarningW(L"  %ls must be between %g and %g\n", key, low, high);

	return result.value;
}

// A [Sound*] section names a wav and how an ini wants it played.
// The file is resolved the same way a [Resource*] filename is:
// beside the ini that declared it first, then beside the dll.
static void ParseSoundSection(const wchar_t *section_name)
{
	wchar_t setting[MAX_PATH];

	if (!GetIniStringAndLog(section_name, L"filename", 0, setting, MAX_PATH)) {
		IniWarningW(L"[%ls] has no filename\n", section_name);
		return;
	}

	wstring path = resolve_section_filename(section_name, setting);

	// volume and speed are both multipliers, speed on the sound's own rate,
	// so it is a pitch shift as well;
	// overlap decides whether a play starts a voice of its own,
	// or restarts the one the section owns:
	float volume = GetClampedIniFloat(section_name, L"volume", 1.0f, 0.0f, SoundEngine::max_volume);
	float speed = GetClampedIniFloat(section_name, L"speed", 1.0f,
			SoundEngine::min_speed, SoundEngine::max_speed);
	bool loop = GetIniBool(section_name, L"loop", false, nullptr);
	bool overlap = GetIniBool(section_name, L"overlap", false, nullptr);

	SoundEngine::Declare(section_name, path, volume, speed, loop, overlap);
}

void ParseSoundSections()
{
	SoundEngine::forget_sounds();

	IniSections::iterator lower = ini_sections.lower_bound(wstring(L"Sound"));
	IniSections::iterator upper = prefix_upper_bound(ini_sections, wstring(L"Sound"));

	for (IniSections::iterator i = lower; i != upper; i++) {
		LogInfoW(L"[%s]\n", i->first.c_str());
		ParseSoundSection(i->first.c_str());
	}
}

// A mod's buffers load as one group and its textures as another:
// the declaring ini (its namespace) plus whether the file becomes a buffer.
static wstring file_group_key(const wchar_t* section_name, const CustomResource* custom_resource)
{
	wstring ini_namespace;
	get_section_namespace(section_name, &ini_namespace);

	return ini_namespace + (custom_resource->IsBuffer() ? L"|buffer" : L"|texture");
}

void ParseResourceSections()
{
	// Edges point at entries of the maps cleared below:
	ClearDeferredBindFlags();
	customResourcePools.clear();
	customResources.clear();

	IniSections::iterator lower = ini_sections.lower_bound(wstring(L"Pool"));
	IniSections::iterator upper = prefix_upper_bound(ini_sections, wstring(L"Pool"));

	for (IniSections::iterator i = lower; i != upper; i++) {
		wstring section_name = i->first;

		LogInfoW(L"[%s]\n", section_name.c_str());

		ParseResourcePoolSection(section_name.c_str());
	}

	lower = ini_sections.lower_bound(wstring(L"Resource"));
	upper = prefix_upper_bound(ini_sections, wstring(L"Resource"));

	std::map<wstring, std::vector<CustomResource*>> file_groups;

	for (IniSections::iterator i = lower; i != upper; i++) {
		wstring section_name = i->first;

		LogInfoW(L"[%s]\n", section_name.c_str());

		CustomResource *custom_resource = ParseResourceSection(section_name.c_str(), nullptr);
		if (G->resources.async_resource_load && !custom_resource->ini_desc.filename.empty())
			file_groups[file_group_key(section_name.c_str(), custom_resource)].push_back(custom_resource);
	}

	for (const auto &group : file_groups)
		group_custom_resource_reads(group.second);
}

void ParseFilterSections()
{
	resourceFilters.clear();

	xxmi::ParseFilterSections(ini_sections,
		[](const wstring &id) -> xxmi::FilterDesc & { return resourceFilters[id]; },
		[](const wstring &message) { LogInfoW(L"%ls", message.c_str()); }, WarnIniParser);
}
