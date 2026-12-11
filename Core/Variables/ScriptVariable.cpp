#include "ScriptVariable.h"

namespace xxmi {

void ScriptVariable::CopyStateFrom(const ScriptVariable &src)
{
	fval = src.fval;
	flags = src.flags;
}

}
