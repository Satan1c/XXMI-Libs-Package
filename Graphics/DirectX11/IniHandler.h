#include "HackerDevice.h"
#include "../../Script/Ini/IniDocument.h"

#include <string_view>

void FlagConfigReload(HackerDevice *device, void *private_data);
void ToggleInput(HackerDevice *device, void *private_data);
void LoadConfigFile();
void ReloadConfig(HackerDevice *device);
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
bool TryParseFloatLiteral(const wstring &val, float &out);
int GetIniString(const wchar_t *section, const wchar_t *key, const wchar_t *def,
		 wchar_t *ret, unsigned size);
bool GetIniString(const wchar_t *section, const wchar_t *key, const wchar_t *def, std::string *ret);
int GetIniStringAndLog(const wchar_t *section, const wchar_t *key, const wchar_t *def,
		 wchar_t *ret, unsigned size);
template <class T1, class T2>
T2 GetIniEnumClass(const wchar_t *section, const wchar_t *key, T2 def, bool *found,
		struct EnumName_t<T1, T2> *enum_names);

inline wchar_t ascii_tolower(wchar_t c);
bool get_namespaced_section_name_lower(const wstring *section, const wstring *ini_namespace, wstring *ret);
bool get_section_namespace(const wchar_t *section, wstring *ret);
wstring get_namespaced_var_name_lower(const wstring& low_name, const wstring* ini_namespace);

CommandListVariable* RegisterGlobalVariable(wstring& name, float* fval, VariableFlags flags);
