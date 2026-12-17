#pragma once

#include "D3D11Device.h"
#include "D3D11ScriptBackend.h"
#include "../../Script/Host/IniHost.h"
#include "../../Script/Ini/IniDocument.h"
#include "../../Script/Ini/IniSettings.h"
#include "../../Script/Ini/IniSectionRules.h"
#include "../../Graphics/DirectX11/Input/input.h"

#include <string_view>

void FlagConfigReload(void *private_data);
bool RegisterIniKeyBinding(LPCWSTR app, LPCWSTR key,
		InputCallback down_cb, InputCallback up_cb, int auto_repeat,
		void *private_data, InputDisableScope input_disable_scope = InputDisableScope::INVALID);
std::wstring user_friendly_ini_key_binding(LPCWSTR app, LPCWSTR iniKey);

void ToggleInput(void *private_data);
void LoadConfigFile();
void ReloadConfig(xxmi::d3d11::D3D11Device *device);
bool SavePersistentSettings(bool force = false);
bool SaveUnknownPersistentSettings();

using xxmi::IniSectionVector;

using xxmi::IniValueTypeName;

using xxmi::GetIniSection;
using xxmi::GetIniInt;
using xxmi::GetIniBool;
using xxmi::GetIniFloat;
using xxmi::GetIniString;
using xxmi::GetIniStringAndLog;
using xxmi::GetIniStringMultipleKeys;
using xxmi::GetIniHash;
using xxmi::GetIniHexString;
using xxmi::EnumParseError;
using xxmi::GetIniEnum;
using xxmi::GetIniBoolOrInt;
using xxmi::GetIniBoolIntOrEnum;
using xxmi::GetIniEnumClass;
using xxmi::ParseEnum;
using xxmi::get_section_namespace;

using xxmi::SectionPrefix;
using xxmi::get_namespaced_section_name_lower;

CommandListVariable* RegisterGlobalVariable(wstring& name, float* fval, VariableFlags flags);
