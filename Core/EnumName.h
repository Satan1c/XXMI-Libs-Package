#pragma once

#include <cstddef>
#include <cwchar>

// Less dependencies for inclusion in portable Core translation units:
// moved here from Graphics/Common/util_min.h so the portable half of the
// tree can use it without pulling in backend headers.

// Grant enums sensible powers that were taken away when C++ ignored C
#define SENSIBLE_ENUM(ENUMTYPE) \
inline int operator | (ENUMTYPE a, ENUMTYPE b) { return (((int)a) | ((int)b)); } \
inline int operator & (ENUMTYPE a, ENUMTYPE b) { return (((int)a) & ((int)b)); } \
inline int operator ^ (ENUMTYPE a, ENUMTYPE b) { return (((int)a) ^ ((int)b)); } \
inline int operator ~ (ENUMTYPE a) { return (~((int)a)); } \
inline ENUMTYPE &operator |= (ENUMTYPE &a, ENUMTYPE b) { return (ENUMTYPE &)(((int &)a) |= ((int)b)); } \
inline ENUMTYPE &operator &= (ENUMTYPE &a, ENUMTYPE b) { return (ENUMTYPE &)(((int &)a) &= ((int)b)); } \
inline ENUMTYPE &operator ^= (ENUMTYPE &a, ENUMTYPE b) { return (ENUMTYPE &)(((int &)a) ^= ((int)b)); } \
inline bool operator || (ENUMTYPE a,  ENUMTYPE b) { return (((int)a) || ((int)b)); } \
inline bool operator || (    bool a,  ENUMTYPE b) { return (((int)a) || ((int)b)); } \
inline bool operator || (ENUMTYPE a,      bool b) { return (((int)a) || ((int)b)); } \
inline bool operator && (ENUMTYPE a,  ENUMTYPE b) { return (((int)a) && ((int)b)); } \
inline bool operator && (    bool a,  ENUMTYPE b) { return (((int)a) && ((int)b)); } \
inline bool operator && (ENUMTYPE a,      bool b) { return (((int)a) && ((int)b)); } \
inline bool operator ! (ENUMTYPE a) { return (!((int)a)); }

namespace xxmi {

template <class T1, class T2>
struct EnumName_t {
	T1 name;
	T2 val;
};

namespace core {

// Case-insensitive comparison matching _wcsnicmp for ASCII keywords
// (every enum-name table in the tree is ASCII), without locale or CRT.
inline int enum_wicmp_range(const wchar_t *a, const wchar_t *b, size_t len)
{
	for (size_t i = 0; i < len; i++) {
		int ca = towlower(a[i]);
		int cb = towlower(b[i]);
		if (ca != cb)
			return ca - cb;
		if (!a[i])
			return 0;
	}
	return 0;
}

// To use this function be sure to terminate an EnumName_t list with {NULL, 0}
// as it cannot use ArraySize on passed in arrays.
// Two template parameters: call sites (and explicit instantiations) supply
// the name and value types; T3 is always deduced from the argument.
template <class T1, class T2, class T3 = const wchar_t*>
inline T2 lookup_enum_val(const EnumName_t<T1, T2> *enum_names, T3 name, size_t len, T2 def, bool *found = nullptr)
{
	for (; enum_names->name; enum_names++) {
		if (!enum_wicmp_range(name, enum_names->name, len)) {
			if (found)
				*found = true;
			return enum_names->val;
		}
	}

	if (found)
		*found = false;

	return def;
}

// Full-string, case-insensitive lookup (the _autoicmp path). The space-
// splitting variants of parse_enum_option_string live in the backend: they
// depend on LogOverlayW for unknown-option warnings.
template <class T1, class T2, class T3 = const wchar_t*>
inline T2 lookup_enum_val(const EnumName_t<T1, T2> *enum_names, T3 name, T2 def, bool *found = nullptr)
{
	size_t len = 0;
	while (name[len])
		len++;

	for (; enum_names->name; enum_names++) {
		if (!enum_wicmp_range(name, enum_names->name, len)) {
			if (found)
				*found = true;
			return enum_names->val;
		}
	}

	if (found)
		*found = false;

	return def;
}

template <class T1, class T2, class T3 = int>
inline T1 lookup_enum_name(const EnumName_t<T1, T2> *enum_names, T3 val)
{
	for (; enum_names->name; enum_names++) {
		if (val == enum_names->val)
			return enum_names->name;
	}

	return nullptr;
}

}
}
