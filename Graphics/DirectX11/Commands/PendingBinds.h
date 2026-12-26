#pragma once

#include <array>
#include <bitset>
#include <cstdint>
#include <d3d11_1.h>
#include <stdint.h>
#include "Graphics/DirectX11/State/D3D11StateTracker.h"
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

	// Slots the pixel shader reads, whether or not a texture was bound to them.
	std::bitset<SLOT_COUNT> declared_slots;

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

// Shader resource and constant buffer binds a command list run has made but not yet sent to D3D,
// so that consecutive ones can go out as few multi-slot calls.
// Only the bind is postponed, never the evaluation of what to bind:
// the sources, slots and views are all resolved when the command runs.
//
// The command list runtime flushes it before anything that could read or write a t or cb slot,
// and at the end of every top level run, so nothing outside a run sees it.
class PendingBinds {
public:
	// Binds slots [first, first + count) of one stage with one call:
	typedef void (*Setter)(xxmi::d3d11::D3D11StateTracker &tracker, wchar_t shader_type, UINT first, UINT count,
			ID3D11ShaderResourceView *const *views);
	typedef void (*ConstantBufferSetter)(xxmi::d3d11::D3D11StateTracker &tracker, wchar_t shader_type, UINT first, UINT count,
			ID3D11Buffer *const *buffers);
	// Windows are given in constants of 16 bytes, as XXSetConstantBuffers1 takes them:
	typedef void (*ConstantBufferRegionSetter)(xxmi::d3d11::D3D11StateTracker &tracker, wchar_t shader_type, UINT first, UINT count,
			ID3D11Buffer *const *buffers, const UINT *cb_first, const UINT *cb_counts);

	PendingBinds();
	~PendingBinds();
	PendingBinds(const PendingBinds&) = delete;
	PendingBinds& operator=(const PendingBinds&) = delete;

	// False, and nothing recorded, for a stage or slot that does not exist.
	// A null view is recorded like any other, and the last write to a slot wins:
	bool RecordShaderResource(wchar_t shader_type, unsigned slot, ID3D11ShaderResourceView *view);

	// False, and nothing recorded, when the bind cannot share a multi-slot call with others:
	// the runtime drops the whole call if any one buffer or window in it is invalid,
	// so what it would reject, or what this cannot tell is valid, is left to be bound on its own.
	// A bind with a window goes out by a different call from one without, so a run of slots is split between them.
	bool RecordConstantBuffer(wchar_t shader_type, unsigned slot, ID3D11Buffer *buffer, bool region, UINT first, UINT count);

	bool Empty() const { return !pending; }

	// While held, the end of a top level run leaves the binds pending for the runs that follow:
	void Hold() { held++; }
	void Unhold() { held--; }
	void EnterRun() { run_depth++; }
	void LeaveRun() { run_depth--; }

	// Only the outermost run may leave them pending:
	// a nested one is started by a command that goes on to read the real slots.
	bool KeptAtRunEnd() const { return held && run_depth == 1; }

	// Returns whether anything was bound:
	bool Flush(xxmi::d3d11::D3D11StateTracker &tracker, Setter setter, ConstantBufferSetter cb_setter, ConstantBufferRegionSetter cb_region_setter);

private:
	static const unsigned STAGE_COUNT = 6;
	static const unsigned SLOT_COUNT = D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT;
	static const unsigned MASK_WORDS = SLOT_COUNT / 64;
	static const unsigned CB_SLOT_COUNT = D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT;

	struct ConstantBuffer {
		ID3D11Buffer *buffer;
		UINT first;
		UINT count;
		bool region;
	};

	struct Stage {
		// Never zeroed: an entry is valid only while its bit in dirty is set.
		ID3D11ShaderResourceView *views[SLOT_COUNT];
		uint64_t dirty[MASK_WORDS];
		// Likewise, with the bits in cb_dirty:
		ConstantBuffer cbs[CB_SLOT_COUNT];
		uint64_t cb_dirty;
	};

	Stage stages[STAGE_COUNT];
	bool pending;
	unsigned held;
	unsigned run_depth;

	static void DropRedundantShaderResources(Stage &stage, wchar_t shader_type, xxmi::d3d11::D3D11StateTracker &tracker);
	static void DropRedundantConstantBuffers(Stage &stage, wchar_t shader_type, xxmi::d3d11::D3D11StateTracker &tracker);
	bool FlushStage(Stage &stage, wchar_t shader_type, xxmi::d3d11::D3D11StateTracker &tracker, Setter setter);
	bool FlushConstantBuffers(Stage &stage, wchar_t shader_type, xxmi::d3d11::D3D11StateTracker &tracker,
			ConstantBufferSetter cb_setter, ConstantBufferRegionSetter cb_region_setter);
	static unsigned ConstantBufferRunEnd(const Stage &stage, unsigned first);
	static void BindConstantBufferRun(const Stage &stage, wchar_t shader_type, xxmi::d3d11::D3D11StateTracker &tracker, unsigned first, unsigned end,
			ConstantBufferSetter cb_setter, ConstantBufferRegionSetter cb_region_setter);
	static void ReleaseStage(Stage &stage);
};

// Counts a command list run on the context, so that a nested one can be told from the outermost.
class PendingBindsRun {
public:
	explicit PendingBindsRun(PendingBinds &binds) : binds(binds) { binds.EnterRun(); }
	~PendingBindsRun() { binds.LeaveRun(); }
	PendingBindsRun(const PendingBindsRun&) = delete;
	PendingBindsRun& operator=(const PendingBindsRun&) = delete;

private:
	PendingBinds &binds;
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
