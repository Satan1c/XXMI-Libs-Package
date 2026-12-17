#pragma once

namespace xxmi {

// Base of the backend objects that parsers hold on to without looking inside, such as custom resources, pools and filters.
// The virtual destructor lets a parsed target own the ones the backend builds while parsing.
class BackendObject {
public:
	virtual ~BackendObject() = default;
};

}
