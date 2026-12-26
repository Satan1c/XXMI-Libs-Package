// What a released device takes out of the shader maps, and what it leaves for the other devices.
#include "Core/DeviceShaders.h"
#include "tests/test_support.h"

#include <unordered_map>

using namespace xxmi::core;

namespace {

struct FakeObject {
	int device = 0;
	bool released_by_game = false;
};

struct FakeDevice {};

const FakeDevice devices[3] = {};

struct FakeReloadInfo {
	const FakeDevice *device = nullptr;
	FakeObject *linkage = nullptr;
	FakeObject *replacement = nullptr;
};

struct FakeMaps {
	std::unordered_map<FakeObject *, FakeObject *> originals;
	std::unordered_map<FakeObject *, FakeReloadInfo> reloaded;

	auto Take(const int device)
	{
		return TakeDeviceShaders(originals, reloaded, &devices[device], [device](const FakeObject *object) {
			// Only the DLL's own references may be asked for their device:
			EXPECT_FALSE(object->released_by_game);

			return object->device == device;
		});
	}
};

void TestTakesTheShadersOfOneDevice()
{
	FakeMaps maps;
	FakeObject first = { 1 };
	FakeObject first_patch = { 1 };
	FakeObject second = { 2 };
	FakeObject second_patch = { 2 };

	maps.originals = { { &first, &first }, { &second, &second } };
	maps.reloaded = { { &first, { &devices[1], nullptr, &first_patch } }, { &second, { &devices[2], nullptr, &second_patch } } };

	const auto taken = maps.Take(1);

	EXPECT_EQ(taken.shaders.size(), 1u);
	EXPECT_TRUE(taken.shaders[0] == &first);
	EXPECT_EQ(taken.reload_infos.size(), 1u);
	EXPECT_TRUE(taken.reload_infos[0].replacement == &first_patch);

	EXPECT_EQ(maps.originals.size(), 1u);
	EXPECT_TRUE(maps.originals.at(&second) == &second);
	EXPECT_EQ(maps.reloaded.size(), 1u);
	EXPECT_TRUE(maps.reloaded.at(&second).replacement == &second_patch);
}

void TestKeyMayBeAReleasedShader()
{
	FakeMaps maps;
	FakeObject game_shader = { 1, true };
	FakeObject original = { 1 };

	maps.originals = { { &game_shader, &original } };
	maps.reloaded = { { &game_shader, { &devices[1] } } };

	const auto taken = maps.Take(1);

	EXPECT_TRUE(taken.shaders[0] == &original);
	EXPECT_TRUE(maps.originals.empty());
	EXPECT_TRUE(maps.reloaded.empty());
}

void TestLinkageWithoutAnOriginal()
{
	FakeMaps maps;
	FakeObject game_shader = { 1, true };
	FakeObject linkage = { 1 };

	maps.reloaded = { { &game_shader, { &devices[1], &linkage, nullptr } } };

	const auto taken = maps.Take(1);

	EXPECT_EQ(taken.reload_infos.size(), 1u);
	EXPECT_TRUE(taken.reload_infos[0].linkage == &linkage);
	EXPECT_TRUE(maps.reloaded.empty());
}

void TestEntryWithoutAnyObject()
{
	FakeMaps maps;
	FakeObject game_shader = { 1, true };
	FakeObject other_shader = { 2, true };

	maps.reloaded = { { &game_shader, { &devices[1] } }, { &other_shader, { &devices[2] } } };

	const auto taken = maps.Take(1);

	EXPECT_EQ(taken.reload_infos.size(), 1u);
	EXPECT_EQ(maps.reloaded.size(), 1u);
	EXPECT_TRUE(maps.reloaded.contains(&other_shader));
}

void TestReplacementOnAnotherDevice()
{
	FakeMaps maps;
	FakeObject shader = { 1 };
	FakeObject replacement = { 2 };

	maps.originals = { { &shader, &shader } };
	maps.reloaded = { { &shader, { &devices[1], nullptr, &replacement } } };

	const auto taken = maps.Take(2);

	EXPECT_EQ(taken.shaders.size(), 1u);
	EXPECT_TRUE(taken.shaders[0] == &replacement);
	EXPECT_TRUE(taken.reload_infos.empty());

	// The shader itself belongs to a device that is still alive:
	EXPECT_EQ(maps.originals.size(), 1u);
	EXPECT_TRUE(maps.reloaded.at(&shader).replacement == nullptr);
}

}

int main()
{
	TestTakesTheShadersOfOneDevice();
	TestKeyMayBeAReleasedShader();
	TestLinkageWithoutAnOriginal();
	TestEntryWithoutAnyObject();
	TestReplacementOnAnotherDevice();

	return 0;
}
