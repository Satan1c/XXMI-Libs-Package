#pragma once

#include <utility>
#include <vector>

namespace xxmi::core {

// The references the shader maps held on one device's objects. The caller owns them.
template <typename OriginalMap, typename ReloadMap>
struct DeviceShaders {
	std::vector<typename OriginalMap::mapped_type> shaders;
	std::vector<typename ReloadMap::mapped_type> reload_infos;
};

// Erases the shaders of one device from both maps.
// belongs(object) says whether a live object was created on that device.
// It is only asked about objects the maps own: a key may be a shader the game has already released.
// A reload entry can own no object at all, so it names its device itself.
template <typename OriginalMap, typename ReloadMap, typename Device, typename Belongs>
DeviceShaders<OriginalMap, ReloadMap> TakeDeviceShaders(OriginalMap &originals, ReloadMap &reloaded, const Device *device, Belongs &&belongs)
{
	DeviceShaders<OriginalMap, ReloadMap> taken;

	const auto take_reload_info = [&](const typename ReloadMap::iterator entry) {
		taken.reload_infos.push_back(std::move(entry->second));
		return reloaded.erase(entry);
	};

	for (auto original = originals.begin(); original != originals.end();) {
		if (!belongs(original->second)) {
			++original;
			continue;
		}

		const auto entry = reloaded.find(original->first);
		if (entry != reloaded.end())
			take_reload_info(entry);

		taken.shaders.push_back(original->second);
		original = originals.erase(original);
	}

	for (auto entry = reloaded.begin(); entry != reloaded.end();) {
		auto &info = entry->second;

		if (info.device == device) {
			entry = take_reload_info(entry);
			continue;
		}

		// reload_fixes creates every replacement on the device it runs on, so this shader can be another device's:
		// only the replacement goes.
		if (info.replacement && belongs(info.replacement)) {
			taken.shaders.push_back(info.replacement);
			info.replacement = nullptr;
		}

		++entry;
	}

	return taken;
}

}
