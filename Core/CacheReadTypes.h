#pragma once

#include "State/ResourceState.h"

namespace xxmi {

// The buffer types that region hashes and store read from the resource data cache.
// Collected while the command lists are parsed.
class CacheReadTypes {
public:
	void Clear() { mTypes = DataCacheBindFlags::INVALID; }

	void Note(const DataCacheBindFlags types) { mTypes |= types; }

	// The draw time consumers of region hashes only hash vertex and index buffers:
	// the TextureOverride match, the hunting overlay and frame analysis.
	// The last two can be switched on after load, so these two types are always included.
	[[nodiscard]] DataCacheBindFlags Types() const
	{
		DataCacheBindFlags types = mTypes;

		types |= DataCacheBindFlags::VERTEX_BUFFER;
		types |= DataCacheBindFlags::INDEX_BUFFER;
		return types;
	}

private:
	DataCacheBindFlags mTypes = DataCacheBindFlags::INVALID;
};

// Caching a buffer type diverts every Map of it, so region hashing only adds what the loaded INIs read.
inline DataCacheBindFlags EffectiveCacheTypes(DataCacheBindFlags user, const bool track_region_hashes, const DataCacheBindFlags read_types)
{
	if (track_region_hashes)
		user |= read_types;

	return user;
}

// A widened mask can reach a buffer type that kept no Map tracking while it was uncached, so data cached earlier may be stale.
inline bool CacheTypesWidened(DataCacheBindFlags before, DataCacheBindFlags after)
{
	return (static_cast<int>(after) & ~static_cast<int>(before)) != 0;
}

} // namespace xxmi
