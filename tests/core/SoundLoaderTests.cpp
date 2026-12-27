// tests/core/SoundLoaderTests.cpp
#include "Core/Sound/SoundLoader.h"
#include "tests/test_support.h"

#include <chrono>
#include <future>
#include <mutex>
#include <stdexcept>

using namespace xxmi::core;

static const std::wstring broken_path = L"broken.wav";

// "Decodes" a path to itself, once the test lets it.
class FakeDecoder {
public:
	FakeDecoder() : released(release.get_future().share()) {}

	std::wstring Decode(const std::wstring &path)
	{
		{
			const std::lock_guard<std::mutex> held(mutex);
			decoded_paths.push_back(path);
		}

		if (decodes.fetch_add(1) == 0)
			started.set_value();

		// A test must fail instead of hanging the run.
		EXPECT_TRUE(released.wait_for(std::chrono::seconds(10)) == std::future_status::ready);

		if (path == broken_path)
			throw std::runtime_error("it is broken");

		return path;
	}

	void WaitForStart() { EXPECT_TRUE(started.get_future().wait_for(std::chrono::seconds(10)) == std::future_status::ready); }
	void Release() { release.set_value(); }

	std::vector<std::wstring> DecodedPaths()
	{
		const std::lock_guard<std::mutex> held(mutex);
		return decoded_paths;
	}

private:
	std::mutex mutex;
	std::vector<std::wstring> decoded_paths;
	std::atomic<int> decodes = 0;
	std::promise<void> started;
	std::promise<void> release;
	std::shared_future<void> released;
};

using Loader = SoundLoader<std::wstring>;

// The worker goes first, so that no job outlives what it uses.
struct Fixture {
	FakeDecoder decoder;
	Loader loader{[this](const std::wstring &path) { return decoder.Decode(path); }};
	BackgroundWorker worker;

	void Request(const std::wstring &path) { loader.Request(worker, path, path); }
};

static void test_a_decoded_file_is_taken_once()
{
	Fixture test;

	test.Request(L"a.wav");
	test.decoder.WaitForStart();
	EXPECT_TRUE(test.loader.TakeFinished().empty());

	test.decoder.Release();
	test.worker.Drain();

	const std::vector<Loader::Finished> finished = test.loader.TakeFinished();

	EXPECT_EQ(finished.size(), 1u);
	EXPECT_TRUE(finished[0].key == L"a.wav");
	EXPECT_TRUE(finished[0].decoded == L"a.wav");
	EXPECT_TRUE(finished[0].error.empty());
	EXPECT_TRUE(test.loader.TakeFinished().empty());
}

static void test_a_file_on_its_way_is_not_decoded_twice()
{
	Fixture test;

	test.Request(L"a.wav");
	test.Request(L"a.wav");
	test.decoder.WaitForStart();
	test.Request(L"a.wav");
	test.Request(L"b.wav");
	test.decoder.Release();
	test.worker.Drain();
	test.Request(L"a.wav"); // Decoded, but not taken yet

	EXPECT_EQ(test.loader.TakeFinished().size(), 2u);

	test.worker.Drain();
	EXPECT_TRUE(test.decoder.DecodedPaths() == (std::vector<std::wstring>{L"a.wav", L"b.wav"}));
}

static void test_an_error_is_taken_once()
{
	Fixture test;

	test.decoder.Release();
	test.Request(broken_path);
	test.Request(L"a.wav");
	test.worker.Drain();

	const std::vector<Loader::Finished> finished = test.loader.TakeFinished();

	EXPECT_EQ(finished.size(), 2u);
	EXPECT_FALSE(finished[0].decoded.has_value());
	EXPECT_TRUE(finished[0].error == "it is broken");
	EXPECT_TRUE(finished[1].decoded.has_value());
	EXPECT_TRUE(test.loader.TakeFinished().empty());
}

static void test_a_reload_drops_what_is_on_its_way()
{
	Fixture test;

	test.Request(L"running.wav");
	test.Request(L"queued.wav");
	test.decoder.WaitForStart();
	test.loader.Forget();
	test.decoder.Release();
	test.worker.Drain();

	EXPECT_TRUE(test.loader.TakeFinished().empty());
	EXPECT_TRUE(test.decoder.DecodedPaths() == std::vector<std::wstring>{L"running.wav"});
}

static void test_a_file_is_decoded_again_after_a_reload()
{
	Fixture test;

	test.Request(L"a.wav");
	test.decoder.WaitForStart();
	test.loader.Forget();
	test.Request(L"a.wav");
	EXPECT_TRUE(test.loader.TakeFinished().empty());

	test.decoder.Release();
	test.worker.Drain();

	EXPECT_EQ(test.loader.TakeFinished().size(), 1u);
	EXPECT_EQ(test.decoder.DecodedPaths().size(), 2u);
}

static void test_waiting_plays()
{
	WaitingPlays restarting(false);

	EXPECT_FALSE(restarting.Any());
	restarting.Add(100);
	restarting.Add(200);
	EXPECT_TRUE(restarting.Any());
	EXPECT_TRUE(restarting.Take() == std::vector<double>{200});
	EXPECT_FALSE(restarting.Any());

	WaitingPlays overlapping(true);

	overlapping.Add(0);
	overlapping.Add(0);
	EXPECT_EQ(overlapping.Take().size(), 2u);

	overlapping.Add(0);
	overlapping.Cancel();
	EXPECT_FALSE(overlapping.Any());
	EXPECT_TRUE(overlapping.Take().empty());
}

int main()
{
	test_a_decoded_file_is_taken_once();
	test_a_file_on_its_way_is_not_decoded_twice();
	test_an_error_is_taken_once();
	test_a_reload_drops_what_is_on_its_way();
	test_a_file_is_decoded_again_after_a_reload();
	test_waiting_plays();

	return 0;
}
