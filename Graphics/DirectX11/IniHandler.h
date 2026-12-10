#pragma once

#include "D3D11Device.h"
#include "../../Script/Ini/IniDocument.h"
#include "../../Platform/Windows/input.h"

#include <string_view>

void FlagConfigReload(xxmi::d3d11::D3D11Device *device, void *private_data);
bool RegisterIniKeyBinding(LPCWSTR app, LPCWSTR key,
		InputCallback down_cb, InputCallback up_cb, int auto_repeat,
		void *private_data, InputDisableScope input_disable_scope = InputDisableScope::INVALID);
std::wstring user_friendly_ini_key_binding(LPCWSTR app, LPCWSTR iniKey);

void ToggleInput(xxmi::d3d11::D3D11Device *device, void *private_data);
void LoadConfigFile();
void ReloadConfig(xxmi::d3d11::D3D11Device *device);
void RegisterUnknownSetting(const wchar_t* name, float value);
bool SavePersistentSettings(bool force = false);
bool SaveUnknownPersistentSettings();

using xxmi::IniSectionVector;

template<typename T>
struct IniValueTypeName
{
	static constexpr const wchar_t* value = L"value";
};

template<>
struct IniValueTypeName<float>
{
	static constexpr const wchar_t* value = L"floating-point";
};

template<>
struct IniValueTypeName<int>
{
	static constexpr const wchar_t* value = L"integer";
};

template<>
struct IniValueTypeName<bool>
{
	static constexpr const wchar_t* value = L"boolean";
};

void GetIniSection(IniSectionVector **key_vals, const wchar_t *section);
int GetIniInt(const wchar_t *section, const wchar_t *key, int def, bool *found, bool warn=true);
bool GetIniBool(const wchar_t *section, const wchar_t *key, bool def, bool *found, bool warn=true);
float GetIniFloat(const wchar_t *section, const wchar_t *key, float def, bool *found);
int GetIniString(const wchar_t *section, const wchar_t *key, const wchar_t *def,
		 wchar_t *ret, unsigned size);
bool GetIniString(const wchar_t *section, const wchar_t *key, const wchar_t *def, std::string *ret);
int GetIniStringAndLog(const wchar_t *section, const wchar_t *key, const wchar_t *def,
		 wchar_t *ret, unsigned size);
template <class T1, class T2>
T2 GetIniEnumClass(const wchar_t *section, const wchar_t *key, T2 def, bool *found,
		struct EnumName_t<T1, T2> *enum_names);

bool get_namespaced_section_name_lower(const wstring *section, const wstring *ini_namespace, wstring *ret);
bool get_section_namespace(const wchar_t *section, wstring *ret);

CommandListVariable* RegisterGlobalVariable(wstring& name, float* fval, VariableFlags flags);
