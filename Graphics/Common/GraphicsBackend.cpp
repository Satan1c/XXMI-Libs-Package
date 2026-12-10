#include "GraphicsBackend.h"

#include <cassert>
#include <cstddef>

namespace xxmi {
namespace {

// Fixed storage instead of a vector: registration can run from static
// initializers during DLL load, before the heap is a safe assumption.
constexpr std::size_t max_backends = 8;
const GraphicsBackend *backends[max_backends] = {};
std::size_t backend_count = 0;

}

void BackendRegistry::register_backend(const GraphicsBackend *backend)
{
	// The contract says a rejected backend must never disappear silently.
	// Both rejection cases are caller bugs, so they fail loudly instead of
	// being swallowed: assert keeps this TU portable (no platform logger),
	// and the release build drops the registration deterministically.
	assert(backend != nullptr && "register_backend called with a null backend");
	assert(backend_count < max_backends && "BackendRegistry overflow: backend dropped");

	if (!backend || backend_count >= max_backends)
		return;

	backends[backend_count++] = backend;
}

const GraphicsBackend *BackendRegistry::find(GraphicsApi api)
{
	for (std::size_t i = 0; i < backend_count; ++i)
		if (backends[i]->api() == api)
			return backends[i];

	return nullptr;
}

}
