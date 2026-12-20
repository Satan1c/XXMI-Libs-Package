#pragma once

#include <array>
#include <cstdint>
#include <d3d11_1.h>
#include <map>
#include <optional>
#include <string>

class CommandListState;

struct InitialTexturesSnapshot
{
	static constexpr UINT SLOT_COUNT = D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT;

	// Initial SRVs captured at the beginning of the draw.
	// Non-null means that the slot is eligible for matching.
	std::array<ID3D11ShaderResourceView*, SLOT_COUNT> initial_textures{};

	// Hamming distance accepted for each slot during this draw.
	std::array<uint8_t, SLOT_COUNT> hamming_distance{};

	bool active = false;
	unsigned frame_number = 0;
	unsigned call_number = 0;

	UINT first_srv_slot = 0;
	UINT last_srv_slot = 0;

	InitialTexturesSnapshot()
	{
		hamming_distance.fill(65);
	}

	~InitialTexturesSnapshot();
	void Clear();
	void ResetMatches();

	void SnapshotInitialTextures(CommandListState* state);
};

namespace xxmi { class ScriptCommand; }
class ResourceCopyOperation;
class ResourceCopyTarget;

// A resource bound as an input and as an output at once.
// D3D11 keeps the output and unbinds the input, which no bind command records.
struct BindConflict {
	std::wstring resource;
	std::wstring input_slot;
	std::wstring output_slot;
};

// Follows which custom resource each input and output slot holds,
// while the commands of one command list are parsed in order.
// Anything it cannot follow with certainty empties it,
// so a conflict is never reported by mistake.
class BindHazardTracker {
public:
	// Updates the tracker for a freshly parsed command; reports the conflict a bind of a slot creates.
	std::optional<BindConflict> OnCommand(xxmi::ScriptCommand &command);

	void Reset();

private:
	enum class SlotClass { INPUT, OUTPUT };

	struct Binding {
		SlotClass slot_class;
		std::wstring resource;
	};

	std::optional<BindConflict> OnCopy(ResourceCopyOperation &copy);
	std::optional<BindConflict> OnSlotBind(ResourceCopyTarget &slot, const std::wstring &resource_name);
	void OnSlotUnbind(ResourceCopyTarget &slot);
	void OnResourceAssigned(const std::wstring &resource_name);

	// Keyed by slot name, e.g. "ps-t2" or "o0".
	std::map<std::wstring, Binding> bindings;
};
