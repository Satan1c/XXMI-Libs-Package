#pragma once

#include "ParseEnvironment.h"
#include "ResourceTargetParse.h"

namespace xxmi {

// What a custom resource or pool target stands for while parsing: a pool resolves to the template its elements copy.
BackendResource *CustomResourceOf(const ParsedResourceTarget &target, ParseEnvironment &environment);

// The flags a destination needs of what is bound to it. False for a type that cannot be a destination.
bool UsageNeededBy(const ParsedResourceTarget &dst, ParseEnvironment &environment, ResourceUsageFlags *out);

}
