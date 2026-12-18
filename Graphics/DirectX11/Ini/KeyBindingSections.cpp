#include "../IniHandler.h"
#include "../../../Script/Ini/IniSettings.h"
#include "../../../Script/Ini/IniSectionRules.h"
#include "../../../Script/Host/IniHost.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <sstream>
#include <memory>

#include "Core/Logging/log.h"
#include "../globals.h"
#include "../Commands/Override.h"
#include "../Commands/CommandList.h"
#include "../Commands/PartitionedListGates.h"
#include "../D3D11DispatchDevice.h"
#include "../../../Platform/Windows/Sound/SoundEngine.h"

#include <vector>
#include <cwctype>
#include <unordered_set>

#include "IniShared.h"
#include "KeyBindingSections.h"

bool starts_with_any(const std::wstring& str, const std::unordered_set<std::wstring>& prefixes)
{
	return std::any_of(prefixes.begin(), prefixes.end(),
		[&](const std::wstring& prefix) {
			return str.compare(0, prefix.size(), prefix) == 0;
		});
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

		delay = GetIniInt(id, L"delay", 0, nullptr);
		release_delay = GetIniInt(id, L"release_delay", 0, nullptr);

		// Only keys declared by INIs from "recursive_includes" paths should be disabled by "input_disable_mode = mods".
		const bool is_mod = starts_with_any(i->second.ini_path.empty() ? i->second.ini_namespace : i->second.ini_path, recursive_includes);
		const InputDisableScope input_disable_scope = is_mod ? InputDisableScope::MODS : InputDisableScope::ALL;

		if (type == KeyOverrideType::CYCLE) {
			cycle_preset = make_shared<KeyOverrideCycle>();
			shared_ptr<KeyOverrideCycleBack> cycle_back = make_shared<KeyOverrideCycleBack>(cycle_preset);
			preset = cycle_preset;
			for (wstring key : back)
				RegisterKeyBinding(L"Back", key.c_str(), cycle_back, 0, delay, release_delay, input_disable_scope);
		} else {
			key_preset = make_shared<KeyOverride>(type);
			preset = key_preset;
		}

		if (cycle_preset)
			ParseKeyOverrideCycleSection(*cycle_preset, id);
		else
			ParseOverrideSection(*key_preset, id);

		for (wstring key : keys)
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
	shared_ptr<InputCallbacks> callbacks = make_shared<InputCallbacks>(down_cb, up_cb, private_data);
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
	G->config.SCREEN_FULLSCREEN = -G->config.SCREEN_FULLSCREEN;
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
