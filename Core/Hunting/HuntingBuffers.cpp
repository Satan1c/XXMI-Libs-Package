#include "HuntingBuffers.h"

namespace xxmi::hunting {

namespace {

void PurgeStaleBuffers(std::set<uint32_t> &hashes, std::unordered_map<uint32_t, unsigned> &last_seen_frames,
		const unsigned frame_no, const int lifetime)
{
	for (auto it = last_seen_frames.begin(); it != last_seen_frames.end(); ) {
		uint32_t hash = it->first;
		const unsigned last_frame = it->second;

		bool stale = frame_no - last_frame > static_cast<unsigned>(lifetime);

		if (stale) {
			hashes.erase(hash);
			it = last_seen_frames.erase(it);
		} else {
			++it;
		}
	}
}

}

void TimeoutHuntingBuffers(HuntingState &hunting)
{
	hunting.mVisitedVertexBuffers.clear();
	hunting.mVisitedIndexBuffers.clear();
	hunting.mVisitedVertexShaders.clear();
	hunting.mVisitedPixelShaders.clear();
	hunting.mVisitedComputeShaders.clear();
	hunting.mVisitedGeometryShaders.clear();
	hunting.mVisitedDomainShaders.clear();
	hunting.mVisitedHullShaders.clear();
}

void PurgeStaleVisitedBuffers(HuntingState &hunting, const unsigned frame_no)
{
	PurgeStaleBuffers(hunting.mVisitedVertexBuffers, hunting.mVisitedVertexBuffersLastSeenFrame,
			frame_no, hunting.overlay_buffer_hash_lifetime);
	PurgeStaleBuffers(hunting.mVisitedIndexBuffers, hunting.mVisitedIndexBuffersLastSeenFrame,
			frame_no, hunting.overlay_buffer_hash_lifetime);
}

}
