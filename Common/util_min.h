#pragma once
// Less dependencies for inclusion in Hooked*.cpp that cannot include certain headers

#include "Common/EnumName.h"

// EnumName_t moved to EnumName.h;
// the alias keeps this header's callers unchanged:
template <class T1, class T2>
using EnumName_t = xxmi::EnumName_t<T1, T2>;
