#pragma once

#include <algorithm>
#include <atomic>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "Core/Threading/Threading.h"

namespace xxmi::core {

// Decodes sound files on a worker thread, each one once, for an owner that takes the results when it is ready for them.
// Only the owner calls these, one at a time: the worker writes nothing but the load it was given.
template <typename Decoded>
class SoundLoader {
public:
	using Decode = std::function<Decoded(const std::wstring &path)>;

	struct Finished {
		std::wstring key;
		std::wstring path;
		std::optional<Decoded> decoded; // Empty if the decoder threw
		std::string error;
	};

	explicit SoundLoader(Decode decode) : decode(std::move(decode)) {}

	// Does nothing for a key that is already on its way.
	void Request(BackgroundWorker &worker, const std::wstring &key, const std::wstring &path)
	{
		if (std::ranges::any_of(loads, [&key](const std::shared_ptr<Load> &load) { return load->result.key == key; }))
			return;

		const auto load = std::make_shared<Load>();
		load->result.key = key;
		load->result.path = path;

		// Weak, so that a forgotten load is not decoded, or is freed by the worker once it is.
		worker.Post([decode = decode, requested = std::weak_ptr<Load>(load)] {
			if (const std::shared_ptr<Load> wanted = requested.lock())
				wanted->Run(decode);
		});
		loads.push_back(load);
	}

	[[nodiscard]] std::vector<Finished> TakeFinished()
	{
		std::vector<Finished> finished;

		// Each flag is read once: a load that ends in between waits for the next call.
		const auto done = std::ranges::stable_partition(loads, [](const std::shared_ptr<Load> &load) { return !load->done; });

		for (const std::shared_ptr<Load> &load : done)
			finished.push_back(std::move(load->result));

		loads.erase(done.begin(), done.end());

		return finished;
	}

	// None of the loads so far finishes for the owner any more.
	void Forget()
	{
		loads.clear();
	}

private:
	struct Load {
		Finished result;
		std::atomic<bool> done = false;

		void Run(const Decode &decode)
		{
			try {
				result.decoded.emplace(decode(result.path));
			} catch (const std::exception &error) {
				result.error = error.what();
			}

			done = true;
		}
	};

	Decode decode;
	std::vector<std::shared_ptr<Load>> loads;
};

// The start offsets of the plays that wait for their sound to be decoded.
// The newest replaces the others, as it does for a sound that plays, unless the plays overlap.
class WaitingPlays {
public:
	explicit WaitingPlays(const bool overlap) : overlap(overlap) {}

	void Add(const double start_ms)
	{
		if (!overlap)
			offsets.clear();

		offsets.push_back(start_ms);
	}

	void Cancel()
	{
		offsets.clear();
	}

	[[nodiscard]] bool Any() const
	{
		return !offsets.empty();
	}

	[[nodiscard]] std::vector<double> Take()
	{
		return std::exchange(offsets, {});
	}

private:
	bool overlap;
	std::vector<double> offsets;
};

}
