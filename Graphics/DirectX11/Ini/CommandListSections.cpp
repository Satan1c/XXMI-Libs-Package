#include "Graphics/DirectX11/IniHandler.h"
#include "Script/Ini/IniIncludes.h"
#include "Script/Ini/IniSettings.h"
#include "Script/Ini/IniDocument.h"
#include "Script/Expressions/ExpressionLexer.h"
#include "Script/Commands/CommandParsers.h"
#include "Script/Commands/CommandRegistry.h"
#include "Script/Host/IniHost.h"
#include "Graphics/DirectX11/Commands/D3D11ParseEnvironment.h"
#include "Core/BoundSlots.h"
#include <algorithm>
#include <string>
#include <optional>
#include "Core/Logging/log.h"
#include "Graphics/DirectX11/globals.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Graphics/DirectX11/Commands/PendingBinds.h"
#include "Graphics/DirectX11/Commands/SectionGates.h"
#include "Graphics/DirectX11/Shaders/ShaderRegex.h"
#include <vector>
#include <cwctype>
#include "Graphics/DirectX11/Ini/Sections.h"
#include <iterator>
#include <sstream>
#include <memory>
#include "Graphics/DirectX11/Commands/Override.h"
#include "Graphics/DirectX11/D3D11Device.h"
#include <unordered_set>

bool ParseCommandListLine(const wchar_t *ini_section,
		const wchar_t *lhs, wstring *rhs, wstring *raw_line,
		CommandList *command_list,
		CommandList *explicit_command_list,
		CommandList *pre_command_list,
		CommandList *post_command_list,
		const wstring *ini_namespace)
{
	using xxmi::IniCommandLine;
	static constexpr xxmi::CommandParser parsers[] = {
		// An invalid compound line is already reported:
		// the plain parsers would take its key "$x +" for "$x".
		[](const IniCommandLine &line) {
			return xxmi::ParseCompoundAssignment(line.section, line.key, line.value, line.raw,
					line.destination, line.pre, line.name_space, *line.environment, *line.factory) != xxmi::CompoundAssignmentResult::NOT_COMPOUND;
		},
		[](const IniCommandLine &line) {
			return xxmi::ParseVariableAssignment(line.section, line.key, line.value, line.raw,
					line.destination, line.pre, line.name_space, *line.environment);
		},
		[](const IniCommandLine &line) {
			return xxmi::ParseSoundPropertyAssignment(line.section, line.key, line.value, line.destination,
					line.name_space, *line.environment, *line.factory);
		},
		[](const IniCommandLine &line) {
			return line.raw && !line.explicit_destination &&
				xxmi::ParseFlowControlCommand(line.section, *line.raw, line.name_space, {nullptr, nullptr, line.pre, line.post},
						xxmi::d3d11::GetD3D11ParseEnvironment(), xxmi::d3d11::GetD3D11CommandFactory());
		},
		[](const IniCommandLine &line) {
			return ParseCommandListGeneralCommands(line.section, line.key, line.value,
					line.explicit_destination, line.pre, line.post, line.name_space);
		},
		[](const IniCommandLine &line) {
			return xxmi::ParseIniParamOverride(line.section, line.key, line.value, line.destination, line.name_space,
					*line.environment, *line.factory);
		},
		// An invalid indexed key is already reported.
		[](const IniCommandLine &line) {
			return xxmi::IndexedIniParamPrefixLength(line.key) != 0;
		},
		[](const IniCommandLine &line) {
			return xxmi::ParseResourceCopyTargetDirective(line.section, line.key, *line.value, line.name_space, *line.destination,
					*line.environment, *line.factory);
		},
		[](const IniCommandLine &line) {
			return xxmi::ParseResourceFilterTargetDirective(line.section, line.key, *line.value, line.name_space, *line.destination,
					*line.environment, *line.factory);
		},
	};

	return xxmi::host::ParseCommandListLine({ini_section, lhs, rhs, raw_line, command_list,
			explicit_command_list, pre_command_list, post_command_list, ini_namespace,
			&xxmi::d3d11::GetD3D11CommandFactory(), &xxmi::d3d11::GetD3D11ParseEnvironment()}, parsers);
}

bool ParseCommandListLine(const wchar_t *ini_section,
		const wchar_t *lhs, const wchar_t *rhs, wstring *raw_line,
		CommandList *command_list,
		const wstring *ini_namespace)
{
	wstring srhs = wstring(rhs);

	return ParseCommandListLine(ini_section, lhs, &srhs, raw_line, command_list, command_list, nullptr, nullptr, ini_namespace);
}

static void WarnBindConflict(BindHazardTracker &tracker, CommandList *command_list, size_t old_count,
		const wchar_t *section, const wstring &ini_namespace)
{
	if (command_list->commands.size() <= old_count)
		return;

	std::optional<BindConflict> conflict = tracker.OnCommand(*command_list->commands.back());
	if (!conflict)
		return;

	IniWarningW(L"%ls bound as input %ls and output %ls, the input bind will be dropped\n - [%ls] @ [%ls]\n",
			conflict->resource.c_str(), conflict->input_slot.c_str(), conflict->output_slot.c_str(),
			section, ini_namespace.c_str());
}

// This tries to parse each line in a section in order as part of a command list.
// A list of keys that may be parsed elsewhere can be passed in so that it can warn about unrecognised keys and detect duplicate keys that aren't part of the command list.
void ParseCommandList(const wchar_t *id,
		CommandList *pre_command_list, CommandList *post_command_list,
		const wchar_t *whitelist[], const bool register_command_lists)
{
	const AccumulatedPhaseTimer::Slice parse_slice(reload_sub_timers.command_list_parse);

	// Catch command-list section names missing from CommandListSections.
	if (!IsCommandListSection(id)) {
		LogInfoW(L"BUG: ParseCommandList() called on a section not in the CommandListSections list: %s\n", id);
		DoubleBeepExit();
	}

	LogDebug("Registering command list: %S\n", id);
	if (register_command_lists) {
		registered_command_lists.push_back(pre_command_list);
		if (post_command_list)
			registered_command_lists.push_back(post_command_list);
	}

	IniSectionVector *section = nullptr;
	GetIniSection(&section, id);
	BindHazardTracker pre_hazards, post_hazards;

	const AccumulatedPhaseTimer::Slice compile_slice(reload_sub_timers.command_list_compile);
	xxmi::CompileIniProgram(id, *section, *pre_command_list, post_command_list, whitelist, G->config.user_config,
		[&](const xxmi::IniCommandLine &line) {
			const size_t command_count = line.destination->commands.size();
			CommandNamespaceRecorder namespaces(id, line.pre, line.post);
			if (!ParseCommandListLine(line.section, line.key, line.value, line.raw,
					line.destination, line.explicit_destination, line.pre, line.post, line.name_space))
				return false;
			namespaces.Record(*line.name_space);

			LogInfoW(L"  %ls\n", line.raw->c_str());
			if (xxmi::IsBindHazardBarrier(line.key, *line.raw)) {
				pre_hazards.Reset();
				post_hazards.Reset();
			}

			WarnBindConflict(line.destination == line.pre ? pre_hazards : post_hazards,
					line.destination, command_count, line.section, *line.name_space);
			return true;
		}, WarnIniParser);
}

void ParseConstantsSection()
{
	xxmi::ParseConstantsSection(ParseFloatValue);
}

// List of keys in [CustomShader] sections that are processed in this function.
// Used by ParseCommandList to find any unrecognised lines.
const wchar_t *CustomShaderIniKeys[] = {
	L"vs", L"hs", L"ds", L"gs", L"ps", L"cs",
	L"max_executions_per_frame", L"flags",
	// OM Blend State overrides:
	L"blend", L"alpha", L"mask",
	L"blend[0]", L"blend[1]", L"blend[2]", L"blend[3]",
	L"blend[4]", L"blend[5]", L"blend[6]", L"blend[7]",
	L"alpha[0]", L"alpha[1]", L"alpha[2]", L"alpha[3]",
	L"alpha[4]", L"alpha[5]", L"alpha[6]", L"alpha[7]",
	L"mask[0]", L"mask[1]", L"mask[2]", L"mask[3]",
	L"mask[4]", L"mask[5]", L"mask[6]", L"mask[7]",
	L"alpha_to_coverage", L"sample_mask",
	L"blend_factor[0]", L"blend_factor[1]",
	L"blend_factor[2]", L"blend_factor[3]",
	L"blend_state_merge",
	// OM Depth Stencil State overrides:
	L"depth_enable", L"depth_write_mask", L"depth_func",
	L"stencil_enable", L"stencil_read_mask", L"stencil_write_mask",
	L"stencil_front", L"stencil_back", L"stencil_ref",
	L"depth_stencil_state_merge",
	// RS State overrides:
	L"fill", L"cull", L"front", L"depth_bias", L"depth_bias_clamp",
	L"slope_scaled_depth_bias", L"depth_clip_enable", L"scissor_enable",
	L"multisample_enable", L"antialiased_line_enable",
	L"rasterizer_state_merge",
	// IA State overrides:
	L"topology",
	// Sampler State overrides
	L"sampler", // TODO: add additional sampler parameter 
				// For now due to the lack of sampler as a custom resource only filtering is added no further parameter are implemented
	nullptr
};
static void _EnumerateCustomShaderSections(IniSections::iterator lower, IniSections::iterator upper)
{
	IniSections::iterator i;
	wstring shader_id;

	for (i = lower; i != upper; i++) {
		// Convert section name to lower case so our keys will be consistent in the unordered_map:
		shader_id = i->first;
		std::transform(shader_id.begin(), shader_id.end(), shader_id.begin(), ::towlower);

		// Construct a custom shader in the global list:
		customShaders[shader_id];
	}
}
void EnumerateCustomShaderSections()
{
	IniSections::iterator lower, upper;

	customShaders.clear();

	lower = ini_sections.lower_bound(wstring(L"BuiltInCustomShader"));
	upper = prefix_upper_bound(ini_sections, wstring(L"BuiltInCustomShader"));
	_EnumerateCustomShaderSections(lower, upper);

	lower = ini_sections.lower_bound(wstring(L"CustomShader"));
	upper = prefix_upper_bound(ini_sections, wstring(L"CustomShader"));
	_EnumerateCustomShaderSections(lower, upper);
}

static bool SetsAnyShader(const CustomShader &shader)
{
	return shader.vs_override || shader.hs_override || shader.ds_override
		|| shader.gs_override || shader.ps_override || shader.cs_override;
}

// Run skips a custom shader without commands, so its shaders would silently never be used.
static void WarnShaderWithoutCommands(const CustomShader &shader, const wstring &section)
{
	if (!SetsAnyShader(shader) || !shader.command_list.commands.empty() || !shader.post_command_list.commands.empty())
		return;

	IniWarningW(L"Custom shader has no commands such as Draw or Dispatch, so running it does nothing\n - [%ls]\n", section.c_str());
}

void ParseCustomShaderSections()
{
	CustomShaders::iterator i;
	const wstring *shader_id;
	CustomShader *custom_shader;
	wchar_t setting[MAX_PATH];
	bool failed;
	wstring namespace_path;

	for (i = customShaders.begin(); i != customShaders.end(); i++) {
		shader_id = &i->first;
		custom_shader = &i->second;

		// FIXME: This will be logged in lower case. It would be better
		// to use the original case, but not a big deal:
		LogInfoW(L"[%s]\n", shader_id->c_str());

		failed = false;

		// Flags is currently just applied to every shader in the chain,
		// because it's so rarely needed and it doesn't really matter.
		// We can add vs_flags and so on later if we really need to.
		if (GetIniStringAndLog(shader_id->c_str(), L"flags", 0, setting, MAX_PATH)) {
			custom_shader->compile_flags = parse_enum_option_string<const wchar_t *, D3DCompileFlags, wchar_t*>
				(D3DCompileFlagNames, setting, nullptr);
		}

		get_namespaced_section_path(i->first.c_str(), &namespace_path);

		if (GetIniString(shader_id->c_str(), L"vs", 0, setting, MAX_PATH))
			failed |= custom_shader->compile('v', setting, shader_id, &namespace_path);
		if (GetIniString(shader_id->c_str(), L"hs", 0, setting, MAX_PATH))
			failed |= custom_shader->compile('h', setting, shader_id, &namespace_path);
		if (GetIniString(shader_id->c_str(), L"ds", 0, setting, MAX_PATH))
			failed |= custom_shader->compile('d', setting, shader_id, &namespace_path);
		if (GetIniString(shader_id->c_str(), L"gs", 0, setting, MAX_PATH))
			failed |= custom_shader->compile('g', setting, shader_id, &namespace_path);
		if (GetIniString(shader_id->c_str(), L"ps", 0, setting, MAX_PATH))
			failed |= custom_shader->compile('p', setting, shader_id, &namespace_path);
		if (GetIniString(shader_id->c_str(), L"cs", 0, setting, MAX_PATH))
			failed |= custom_shader->compile('c', setting, shader_id, &namespace_path);

		if (failed) {
			// Don't want to allow a shader to be run if it had an error since we are likely to call Draw or Dispatch.
			// We used to erase this from the customShaders map,
			// but now that the command list in [Constants] is parsed first there could still be a pointer to the erased section.
			// Just skip further processing so the command list in this section is empty,
			// and it will be removed during the optimise_command_lists() call.
			IniWarningBeep();
			continue;
		}

		ParseBlendState(custom_shader, shader_id->c_str());
		ParseDepthStencilState(custom_shader, shader_id->c_str());
		ParseRSState(custom_shader, shader_id->c_str());
		ParseTopology(custom_shader, shader_id->c_str());
		ParseSamplerState(custom_shader, shader_id->c_str());

		custom_shader->max_executions_per_frame =
			GetIniInt(shader_id->c_str(), L"max_executions_per_frame", 0, nullptr);

		ParseCommandList(shader_id->c_str(), &custom_shader->command_list, &custom_shader->post_command_list, CustomShaderIniKeys);
		WarnShaderWithoutCommands(*custom_shader, *shader_id);
	}
}

// "Explicit" means that this parses command lists sections that are *explicitly* called [CommandList*],
// as opposed to other sections that are implicitly command lists (such as ShaderOverride, Present,
// etc).
static void _EnumerateExplicitCommandListSections(IniSections::iterator lower, IniSections::iterator upper)
{
	IniSections::iterator i;
	wstring section_id;

	for (i = lower; i != upper; i++) {
		// Convert section name to lower case so our keys will be consistent in the unordered_map:
		section_id = i->first;
		std::transform(section_id.begin(), section_id.end(), section_id.begin(), ::towlower);

		// Construct an explicit command list section in the global list:
		explicitCommandListSections[section_id];
	}
}
void EnumerateExplicitCommandListSections()
{
	IniSections::iterator lower, upper;

	explicitCommandListSections.clear();

	lower = ini_sections.lower_bound(wstring(L"BuiltInCommandList"));
	upper = prefix_upper_bound(ini_sections, wstring(L"BuiltInCommandList"));
	_EnumerateExplicitCommandListSections(lower, upper);

	lower = ini_sections.lower_bound(wstring(L"CommandList"));
	upper = prefix_upper_bound(ini_sections, wstring(L"CommandList"));
	_EnumerateExplicitCommandListSections(lower, upper);
}

void ParseExplicitCommandListSections()
{
	ExplicitCommandListSections::iterator i;
	ExplicitCommandListSection *command_list_section;
	const wstring *section_id;

	for (i = explicitCommandListSections.begin(); i != explicitCommandListSections.end(); i++) {
		section_id = &i->first;
		command_list_section = &i->second;

		// FIXME: This will be logged in lower case. It would be better
		// to use the original case, but not a big deal:
		LogInfoW(L"[%s]\n", section_id->c_str());
		ParseCommandList(section_id->c_str(), &command_list_section->command_list, &command_list_section->post_command_list, nullptr);
	}
}

void LoadCommandListGlobals()
{
	G->runtime_d3d11.constants_command_list.clear();
	G->runtime_d3d11.post_constants_command_list.clear();
	ForgetPendingConstants();
}

void LoadPresentCommandListGlobals()
{
	G->runtime_d3d11.present_command_list.clear();
	G->runtime_d3d11.post_present_command_list.clear();
}

void LoadClearRtvCommandListGlobals()
{
	G->runtime_d3d11.clear_rtv_command_list.clear();
	G->runtime_d3d11.post_clear_rtv_command_list.clear();
}

void LoadClearDsvCommandListGlobals()
{
	G->runtime_d3d11.clear_dsv_command_list.clear();
	G->runtime_d3d11.post_clear_dsv_command_list.clear();
}

void LoadClearUavUintCommandListGlobals()
{
	G->runtime_d3d11.clear_uav_uint_command_list.clear();
	G->runtime_d3d11.post_clear_uav_uint_command_list.clear();
}

void LoadClearUavFloatCommandListGlobals()
{
	G->runtime_d3d11.clear_uav_float_command_list.clear();
	G->runtime_d3d11.post_clear_uav_float_command_list.clear();
}

static bool is_in_any_folder(const std::wstring& ini_path, const std::unordered_set<std::wstring>& folders)
{
	return std::any_of(folders.begin(), folders.end(),
		[&](const std::wstring& folder) {
			return xxmi::IsIniInFolder(ini_path, folder);
		});
}

static void warn_of_unused_key_options(const wchar_t *id, const KeyOverrideType type, const bool has_back)
{
	std::wstring release_transition;

	if (has_back && type != KeyOverrideType::CYCLE)
		IniWarningW(L"Back= only works with type = cycle\n - [%ls]\n", id);

	if (type != KeyOverrideType::ACTIVATE && type != KeyOverrideType::CYCLE)
		return;

	// A transition time of 0 asks for nothing, so only another number is worth a warning.
	GetIniString(id, L"release_transition", nullptr, &release_transition);
	if (release_transition.find_first_of(L"123456789") != std::wstring::npos)
		IniWarningW(L"release_transition only works with type = hold or toggle\n - [%ls]\n", id);
}

void RegisterPresetKeyBindings()
{
	KeyOverrideType type;
	shared_ptr<InputListener> preset;
	int delay, release_delay;
	IniSections::iterator lower, upper, i;
	vector<wstring> keys;
	vector<wstring> back;

	lower = ini_sections.lower_bound(wstring(L"Key"));
	upper = prefix_upper_bound(ini_sections, wstring(L"Key"));

	for (i = lower; i != upper; i++) {
		const wchar_t *id = i->first.c_str();
		shared_ptr<KeyOverrideCycle> cycle_preset;
		shared_ptr<KeyOverride> key_preset;

		LogInfo("[%S]\n", id);

		keys = GetIniStringMultipleKeys(id, L"Key");
		back = GetIniStringMultipleKeys(id, L"Back");
		if (keys.empty() && back.empty()) {
			IniWarningW(L"Missing Key=\n - [%ls]\n", id);
			continue;
		}

		type = GetIniEnumClass(id, L"type", KeyOverrideType::ACTIVATE, nullptr, KeyOverrideTypeNames);
		warn_of_unused_key_options(id, type, !back.empty());

		delay = GetIniInt(id, L"delay", 0, nullptr);
		release_delay = GetIniInt(id, L"release_delay", 0, nullptr);

		// Only keys declared by INIs from "recursive_includes" paths should be disabled by "input_disable_mode = mods".
		const bool is_mod = is_in_any_folder(i->second.ini_path.empty() ? i->second.ini_namespace : i->second.ini_path, recursive_includes);
		const InputDisableScope input_disable_scope = is_mod ? InputDisableScope::MODS : InputDisableScope::ALL;

		if (type == KeyOverrideType::CYCLE) {
			cycle_preset = make_shared<KeyOverrideCycle>();
			const shared_ptr<KeyOverrideCycleBack> cycle_back = make_shared<KeyOverrideCycleBack>(cycle_preset);
			preset = cycle_preset;
			for (const wstring key : back)
				RegisterKeyBinding(L"Back", key.c_str(), cycle_back, 0, delay, release_delay, input_disable_scope);
		} else {
			key_preset = make_shared<KeyOverride>(type);
			preset = key_preset;
		}

		if (cycle_preset)
			ParseKeyOverrideCycleSection(*cycle_preset, id);
		else
			ParseOverrideSection(*key_preset, id);

		for (const wstring key : keys)
			RegisterKeyBinding(L"Key", key.c_str(), preset, 0, delay, release_delay, input_disable_scope);
	}
}

void EnumeratePresetOverrideSections()
{
	wstring preset_id;
	IniSections::iterator lower, upper, i;

	presetOverrides.clear();

	lower = ini_sections.lower_bound(wstring(L"Preset"));
	upper = prefix_upper_bound(ini_sections, wstring(L"Preset"));

	for (i = lower; i != upper; i++) {
		const wchar_t *id = i->first.c_str();

		// Convert to lower case
		preset_id = id;
		std::transform(preset_id.begin(), preset_id.end(), preset_id.begin(), ::towlower);

		// Construct a preset in the global list:
		presetOverrides[preset_id];
	}
}

void ParsePresetOverrideSections()
{
	PresetOverrideMap::iterator i;
	PresetOverride *preset;

	for (i = begin(presetOverrides); i != end(presetOverrides); i++) {
		const wchar_t *id = i->first.c_str();
		preset = &i->second;

		LogInfo("[%S]\n", id);

		// Read parameters from ini
		ParseOverrideSection(*preset, id);
		preset->unique_triggers_required = GetIniInt(id, L"unique_triggers_required", 0, nullptr);
	}
}

void FlagConfigReload(void *private_data)
{
	// When we reload the configuration,
	// we are going to clear the existing key bindings and reassign them.
	// Naturally this is not a safe thing to do from inside a key binding callback,
	// so we just set a flag and do this after the input subsystem has finished dispatching calls.
	G->config.gReloadConfigPending = true;

	// We defer wiping the user config (if requested) until the reload in case something marks the user config as dirty between now and then:
	G->config.gWipeUserConfig = !!private_data;
}

bool RegisterIniKeyBinding(LPCWSTR app, LPCWSTR iniKey,
		InputCallback down_cb, InputCallback up_cb, int auto_repeat,
		void *private_data, InputDisableScope input_disable_scope)
{
	const shared_ptr<InputCallbacks> callbacks = make_shared<InputCallbacks>(down_cb, up_cb, private_data);
	wchar_t keyName[MAX_PATH];

	if (!GetIniString(app, iniKey, 0, keyName, MAX_PATH))
		return false;

	RegisterKeyBinding(iniKey, keyName, callbacks, auto_repeat, 0, 0, input_disable_scope);
	return true;
}

// Format a key binding from the ini file into a user friendly manner,
// intended for cases where we might want to show a key binding on the overlay.
// "no_modifiers VK_F10" -> "F10" "ctrl alt no_shift VK_F10" -> "Ctrl+Alt+F10"
wstring user_friendly_ini_key_binding(LPCWSTR app, LPCWSTR iniKey)
{
	wchar_t keyName[MAX_PATH];
	wstring ret;

	if (!GetIniString(app, iniKey, 0, keyName, MAX_PATH))
		return L"<None>";

	std::wistringstream tokens(keyName);
	std::wstring token;

	while (std::getline(tokens, token, L' ')) {
		if (!_wcsnicmp(token.c_str(), L"no_", 3))
			continue;

		if (!_wcsnicmp(token.c_str(), L"VK_", 3))
			token.erase(0, 3);

		if (token.empty())
			continue;

		if (!ret.empty())
			ret += L'+';

		token[0] = towupper(token[0]);
		std::transform(token.begin() + 1, token.end(), token.begin() + 1, ::towlower);

		ret += token;
	}

	return ret;
}

void ToggleInput(void *private_data)
{
	input_settings.disable_input = !input_settings.disable_input;
	LogOverlayW(LOG_INFO, L"> %ls %ls key bindings\n", input_settings.disable_input ? L"Disabled" : L"Enabled", lookup_enum_name(InputDisableScopeNames, input_settings.disable_scope));
}

void ToggleFullScreen(void *private_data)
{
	// SCREEN_FULLSCREEN has several options now,
	// so to preserve the current setting when toggled off we negate it:
	G->config.SCREEN_FULLSCREEN = G->config.SCREEN_FULLSCREEN ? -G->config.SCREEN_FULLSCREEN : 1;
	LogInfo("> full screen forcing toggled to %d (will not take effect until next mode switch)\n", G->config.SCREEN_FULLSCREEN);
}

void ForceFullScreen(void *private_data)
{
	xxmi::d3d11::D3D11Device *device = xxmi::d3d11::RequireDispatchDevice(__func__);
	IDXGISwapChain1 *swap_chain;

	if (!device)
		return;

	xxmi::d3d11::D3D11SwapChain *swapchain = device->GetSwapChain();

	LogInfo("> Switching to exclusive full screen mode\n");

	if (!swapchain) {
		LogOverlay(LOG_DIRE, "force_full_screen_on_key: Unable to find swap chain\n");
		return;
	}

	swap_chain = swapchain->GetOrigSwapChain1();

	swap_chain->SetFullscreenState(TRUE, nullptr);
	swap_chain->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH);
}
