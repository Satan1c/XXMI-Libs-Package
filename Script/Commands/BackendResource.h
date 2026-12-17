#pragma once

#include "../Ini/CustomResourceDesc.h"
#include "BackendObject.h"

namespace xxmi {

// A custom resource as parsers see it: they only ever ask what it must support.
class BackendResource : public BackendObject {
public:
	virtual ResourceUsageFlags UsageFlags() const = 0;
	virtual const std::wstring &Name() const = 0;

	// Reaches every resource that shares this one's flags (the elements of its pool); false when the flags are refused.
	virtual bool AddUsageFlags(const ResourceUsageFlags &extra) = 0;
};

}
