#pragma once

// Index of the file names in the ShaderFixes directory:
// shader creation skips file system probes for shaders with no replacement.

#include <cwctype>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace xxmi::core {

// Every member takes `lock_`, a leaf lock: nothing else is acquired while it is held,
// so callers may hold any other lock.
class ShaderFixesIndex {
public:
	// Call before listing the directory, then finish with Rebuild() or Invalidate().
	// Files added in between are kept: the listing may predate them.
	// Rebuilds are counted, so overlapping ones are safe.
	void BeginRebuild()
	{
		std::lock_guard<std::mutex> lock(lock_);
		rebuilds_in_progress_++;
	}

	// The names of the directory's files, without their path.
	// An empty or failed scan is not the same as an empty directory:
	// use Invalidate() when the directory could not be listed.
	void Rebuild(const std::vector<std::wstring> &file_names)
	{
		std::unordered_set<std::wstring> names;
		for (const std::wstring &file_name : file_names)
			names.insert(Key(file_name));

		std::lock_guard<std::mutex> lock(lock_);
		valid_ = true;
		names_ = std::move(names);
		names_.insert(pending_adds_.begin(), pending_adds_.end());
		EndRebuildLocked();
	}

	// Callers then probe the file system as before.
	void Invalidate()
	{
		std::lock_guard<std::mutex> lock(lock_);
		valid_ = false;
		names_.clear();
		EndRebuildLocked();
	}

	size_t Size() const
	{
		std::lock_guard<std::mutex> lock(lock_);
		return names_.size();
	}

	// 'path' is a file inside the directory; only its file name is looked up.
	// Reports true while the index is invalid.
	bool MayContain(const std::wstring_view path) const
	{
		const std::wstring key = Key(path);

		std::lock_guard<std::mutex> lock(lock_);
		return !valid_ || names_.count(key);
	}

	// Record a file that was just written into the directory.
	void Add(const std::wstring_view path)
	{
		std::wstring key = Key(path);

		std::lock_guard<std::mutex> lock(lock_);
		if (rebuilds_in_progress_)
			pending_adds_.push_back(key);
		if (valid_)
			names_.insert(std::move(key));
	}

	// Windows file names are case-insensitive.
	static std::wstring Key(const std::wstring_view path)
	{
		const size_t leaf = path.find_last_of(L"\\/");
		std::wstring key(leaf == std::wstring_view::npos ? path : path.substr(leaf + 1));

		for (wchar_t &c : key)
			c = static_cast<wchar_t>(std::towlower(c));

		return key;
	}

private:
	// The adds stay listed until the last rebuild in progress ends:
	// every one of those rebuilds may have scanned before them.
	void EndRebuildLocked()
	{
		if (rebuilds_in_progress_ && --rebuilds_in_progress_ == 0)
			pending_adds_.clear();
	}

	mutable std::mutex lock_;
	bool valid_ = false;
	std::unordered_set<std::wstring> names_;
	unsigned rebuilds_in_progress_ = 0;
	std::vector<std::wstring> pending_adds_;
};

} // namespace xxmi::core
