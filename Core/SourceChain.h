#pragma once

namespace xxmi::core {

// Each object stores its direct source, not the root of the chain:
// a later change of that source must reach it too.
// Returns whether the chain from `first` reaches `target`.
// Such a source would close a loop, which never resolves.
template <typename T>
bool SourceChainReaches(const T *first, const T *target, T *T::*source)
{
	for (const T *link = first; link; link = link->*source) {
		if (link == target)
			return true;
	}

	return false;
}

}
