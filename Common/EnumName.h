#pragma once

#include <cstddef>
#include <cwctype>
#include <type_traits>

// Less dependencies for inclusion in portable Core translation units:
// moved here from Common/util_min.h,
// so the portable half of the tree can use it without pulling in backend headers.

// Grant enums sensible powers that were taken away when C++ ignored C.
// MS defines DEFINE_ENUM_FLAG_OPERATORS, but it only covers the bitwise operators and returns enum types,
// so a plain 'if (enum & mask)' still fails.
// The compound assignments go through the underlying type:
// writing an int through a uint8_t or uint16_t enum overruns the object.
// The other operators go through int, so wider enums are rejected at compile time.
#define SENSIBLE_ENUM(ENUMTYPE) \
static_assert(sizeof(std::underlying_type_t<ENUMTYPE>) <= sizeof(int), "SENSIBLE_ENUM operators work on int"); \
inline int operator | (ENUMTYPE a, ENUMTYPE b) { return (static_cast<int>(a) | static_cast<int>(b)); } \
inline int operator & (ENUMTYPE a, ENUMTYPE b) { return (static_cast<int>(a) & static_cast<int>(b)); } \
inline int operator ^ (ENUMTYPE a, ENUMTYPE b) { return (static_cast<int>(a) ^ static_cast<int>(b)); } \
inline int operator ~ (ENUMTYPE a) { return (~static_cast<int>(a)); } \
inline ENUMTYPE &operator |= (ENUMTYPE &a, ENUMTYPE b) { return a = static_cast<ENUMTYPE>(static_cast<std::underlying_type_t<ENUMTYPE>>(a) | static_cast<std::underlying_type_t<ENUMTYPE>>(b)); } \
inline ENUMTYPE &operator &= (ENUMTYPE &a, ENUMTYPE b) { return a = static_cast<ENUMTYPE>(static_cast<std::underlying_type_t<ENUMTYPE>>(a) & static_cast<std::underlying_type_t<ENUMTYPE>>(b)); } \
inline ENUMTYPE &operator ^= (ENUMTYPE &a, ENUMTYPE b) { return a = static_cast<ENUMTYPE>(static_cast<std::underlying_type_t<ENUMTYPE>>(a) ^ static_cast<std::underlying_type_t<ENUMTYPE>>(b)); } \
inline bool operator || (ENUMTYPE a,  ENUMTYPE b) { return (static_cast<int>(a) || static_cast<int>(b)); } \
inline bool operator || (    bool a,  ENUMTYPE b) { return (static_cast<int>(a) || static_cast<int>(b)); } \
inline bool operator || (ENUMTYPE a,      bool b) { return (static_cast<int>(a) || static_cast<int>(b)); } \
inline bool operator && (ENUMTYPE a,  ENUMTYPE b) { return (static_cast<int>(a) && static_cast<int>(b)); } \
inline bool operator && (    bool a,  ENUMTYPE b) { return (static_cast<int>(a) && static_cast<int>(b)); } \
inline bool operator && (ENUMTYPE a,      bool b) { return (static_cast<int>(a) && static_cast<int>(b)); } \
inline bool operator ! (ENUMTYPE a) { return (!static_cast<int>(a)); }

namespace xxmi {

template <class T1, class T2>
struct EnumName_t {
	T1 name;
	T2 val;
};

namespace core {

// Case-insensitive comparison matching _wcsnicmp/_strnicmp for ASCII keywords
// (every enum-name table in the tree is ASCII), without locale or CRT.
// The char type follows T1 so both the wide and the narrow EnumName_t tables instantiate.
// Reads are bounded by len;
// the null-terminator stop is kept so a shorter string still compares equal at its length
// (the old code read one char past the NUL of the shorter side,
// harmless for NUL-terminated tables but not repeated here).
template <class CharT>
int enum_icmp_range(const CharT *a, const CharT *b, const size_t len)
{
	for (size_t i = 0; i < len; i++) {
		const int ca = towlower(a[i]);
		if (const int cb = towlower(b[i]); ca != cb)
			return ca - cb;
		if (!a[i])
			return 0;
	}
	return 0;
}

// Full-string counterpart of enum_icmp_range (_wcsicmp/_stricmp):
// both strings must end at the same position.
template <class CharT>
int enum_icmp_full(const CharT *a, const CharT *b)
{
	for (size_t i = 0;; i++) {
		const int ca = towlower(a[i]);
		if (const int cb = towlower(b[i]); ca != cb)
			return ca - cb;
		if (!a[i])
			return 0;
	}
}

// To use this function be sure to terminate an EnumName_t list with {nullptr, 0},
// as it cannot use ArraySize on passed in arrays.
// Two template parameters: call sites (and explicit instantiations) supply the name and value types;
// T3 is always deduced from the argument.
template <class T1, class T2, class T3 = const wchar_t*>
T2 lookup_enum_val(const EnumName_t<T1, T2> *enum_names, const T3 name, const size_t len, T2 def, bool *found = nullptr)
{
	for (; enum_names->name; ++enum_names) {
		if (!enum_icmp_range(name, enum_names->name, len)) {
			if (found)
				*found = true;
			return enum_names->val;
		}
	}

	if (found)
		*found = false;

	return def;
}

// Full-string, case-insensitive lookup (the _autoicmp path).
// The space- splitting variants of parse_enum_option_string live in the backend:
// they depend on LogOverlayW for unknown-option warnings.
template <class T1, class T2, class T3 = const wchar_t*>
T2 lookup_enum_val(const EnumName_t<T1, T2> *enum_names, const T3 name, T2 def, bool *found = nullptr)
{
	for (; enum_names->name; ++enum_names) {
		if (!enum_icmp_full(name, enum_names->name)) {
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
T1 lookup_enum_name(const EnumName_t<T1, T2> *enum_names, const T3 val)
{
	for (; enum_names->name; ++enum_names) {
		if (val == enum_names->val)
			return enum_names->name;
	}

	return nullptr;
}

// Size-based variants:
// take an explicit element count instead of relying on a NUL sentinel.
// These work with constexpr tables that have no sentinel and let callers pass std::size(array).
// The sentinel-based overloads above stay for the existing call sites;
// new code should prefer these.

template <class T1, class T2, class T3 = const wchar_t*>
T2 lookup_enum_val(const EnumName_t<T1, T2> *enum_names, const size_t count, const T3 name, const size_t len, T2 def, bool *found = nullptr)
{
	for (size_t i = 0; i < count; i++) {
		if (!enum_names[i].name)
			break;
		if (!enum_icmp_range(name, enum_names[i].name, len)) {
			if (found)
				*found = true;
			return enum_names[i].val;
		}
	}

	if (found)
		*found = false;

	return def;
}

template <class T1, class T2, class T3 = const wchar_t*>
T2 lookup_enum_val(const EnumName_t<T1, T2> *enum_names, const size_t count, const T3 name, T2 def, bool *found = nullptr)
{
	for (size_t i = 0; i < count; i++) {
		if (!enum_names[i].name)
			break;
		if (!enum_icmp_full(name, enum_names[i].name)) {
			if (found)
				*found = true;
			return enum_names[i].val;
		}
	}

	if (found)
		*found = false;

	return def;
}

template <class T1, class T2, class T3 = int>
T1 lookup_enum_name(const EnumName_t<T1, T2> *enum_names, const size_t count, const T3 val)
{
	for (size_t i = 0; i < count; i++) {
		if (!enum_names[i].name)
			break;
		if (val == enum_names[i].val)
			return enum_names[i].name;
	}

	return nullptr;
}

}
}
