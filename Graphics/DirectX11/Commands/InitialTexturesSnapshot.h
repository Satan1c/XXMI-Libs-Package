#pragma once

#include <array>
#include <cstdint>
#include <d3d11_1.h>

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
