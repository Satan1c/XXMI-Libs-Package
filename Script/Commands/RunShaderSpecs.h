#pragma once

#include "BackendObject.h"

namespace xxmi {

// "run = CustomShaderFoo": the shader is the backend's own object, which parsers hold without looking inside.
struct RunCustomShaderSpec {
	BackendObject *shader = nullptr;
};

}
