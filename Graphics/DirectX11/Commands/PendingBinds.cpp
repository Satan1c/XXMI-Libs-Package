#include "PendingBinds.h"

#include "../../../Core/PendingBindMasks.h"
#include "../../Common/log.h"

static_assert(D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT % 64 == 0, "the dirty masks are whole words");
static_assert(D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT <= 64, "the constant buffer dirty mask is one word");

static const wchar_t STAGE_LETTERS[] = L"vhdgpc";

static int stage_index(wchar_t shader_type)
{
	for (int i = 0; STAGE_LETTERS[i]; i++) {
		if (STAGE_LETTERS[i] == shader_type)
			return i;
	}

	return -1;
}

// An unknown stage letter is left to the caller: it binds the slot on its own,
// and that setter reports the stage (LogUnknownShaderType in CommandList.cpp).
static void log_slot_out_of_range(wchar_t shader_type, unsigned slot)
{
	LogOverlay(LOG_DIRE, "BUG: Slots %u..%u of \"%C\" are out of range\n", slot, slot + 1, shader_type);
}

// The buffer's description, or false for anything that is not a buffer a constant buffer slot takes.
// The type is asked before the description:
// the pointer may come from a cast of any resource.
static bool constant_buffer_desc(ID3D11Buffer *buffer, D3D11_BUFFER_DESC *desc)
{
	D3D11_RESOURCE_DIMENSION dimension;
	buffer->GetType(&dimension);
	if (dimension != D3D11_RESOURCE_DIMENSION_BUFFER)
		return false;

	buffer->GetDesc(desc);

	return desc->BindFlags & D3D11_BIND_CONSTANT_BUFFER;
}

static bool can_share_call(ID3D11Buffer *buffer, bool region, UINT first, UINT count)
{
	if (region && !xxmi::ValidConstantBufferWindow(first, count, D3D11_REQ_CONSTANT_BUFFER_ELEMENT_COUNT))
		return false;

	if (!buffer)
		return true;

	D3D11_BUFFER_DESC desc;
	if (!constant_buffer_desc(buffer, &desc))
		return false;

	return !region || (uint64_t)first + count <= desc.ByteWidth / 16;
}

PendingBinds::PendingBinds() :
	pending(false),
	held(0),
	run_depth(0)
{
	for (Stage &stage : stages) {
		for (uint64_t &word : stage.dirty)
			word = 0;
		stage.cb_dirty = 0;
	}
}

PendingBinds::~PendingBinds()
{
	for (Stage &stage : stages)
		ReleaseStage(stage);
}

bool PendingBinds::RecordShaderResource(wchar_t shader_type, unsigned slot, ID3D11ShaderResourceView *view)
{
	int index = stage_index(shader_type);
	if (index < 0)
		return false;

	if (slot >= SLOT_COUNT) {
		log_slot_out_of_range(shader_type, slot);
		return false;
	}

	Stage &stage = stages[index];
	uint64_t &word = stage.dirty[slot / 64];
	uint64_t bit = 1ull << (slot % 64);

	// The new reference first: the view being replaced may be this very one.
	if (view)
		view->AddRef();

	if ((word & bit) && stage.views[slot])
		stage.views[slot]->Release();

	stage.views[slot] = view;
	word |= bit;
	pending = true;

	return true;
}

bool PendingBinds::RecordConstantBuffer(wchar_t shader_type, unsigned slot, ID3D11Buffer *buffer, bool region, UINT first, UINT count)
{
	int index = stage_index(shader_type);
	if (index < 0)
		return false;

	if (slot >= CB_SLOT_COUNT) {
		log_slot_out_of_range(shader_type, slot);
		return false;
	}

	if (!can_share_call(buffer, region, first, count))
		return false;

	Stage &stage = stages[index];
	uint64_t bit = 1ull << slot;

	// The new reference first: the buffer being replaced may be this very one.
	if (buffer)
		buffer->AddRef();

	if ((stage.cb_dirty & bit) && stage.cbs[slot].buffer)
		stage.cbs[slot].buffer->Release();

	stage.cbs[slot] = { buffer, first, count, region };
	stage.cb_dirty |= bit;
	pending = true;

	return true;
}

bool PendingBinds::Flush(xxmi::d3d11::D3D11StateTracker &tracker, Setter setter, ConstantBufferSetter cb_setter, ConstantBufferRegionSetter cb_region_setter)
{
	bool bound = false;

	for (unsigned i = 0; i < STAGE_COUNT; i++) {
		if (FlushStage(stages[i], STAGE_LETTERS[i], tracker, setter))
			bound = true;
		if (FlushConstantBuffers(stages[i], STAGE_LETTERS[i], tracker, cb_setter, cb_region_setter))
			bound = true;
		ReleaseStage(stages[i]);
	}

	pending = false;

	return bound;
}

// Clears every dirty slot the mirror knows to hold what the slot would bind, and releases what it held.
// A cleared slot needs no call and splits a run as any clean slot does.
template <typename KnownEqual, typename Release>
static void drop_redundant(wchar_t shader_type, uint64_t *dirty, unsigned slot_count, KnownEqual known_equal, Release release)
{
	xxmi::d3d11::Stage tracked;
	if (!xxmi::d3d11::StageFromShaderType(shader_type, &tracked))
		return;

	unsigned slot = xxmi::NextDirtySlot(dirty, slot_count, 0, true);

	while (slot < slot_count) {
		if (known_equal(tracked, slot)) {
			dirty[slot / 64] &= ~(1ull << (slot % 64));
			release(slot);
		}

		slot = xxmi::NextDirtySlot(dirty, slot_count, slot + 1, true);
	}
}

// Judged at flush, not at record: an output bind in between marks the mirror unknown, and then the slot must go out.
void PendingBinds::DropRedundantShaderResources(Stage &stage, wchar_t shader_type, xxmi::d3d11::D3D11StateTracker &tracker)
{
	drop_redundant(shader_type, stage.dirty, SLOT_COUNT,
		[&](xxmi::d3d11::Stage tracked, unsigned slot) {
			return tracker.IsShaderResourceBound(tracked, slot, stage.views[slot]);
		},
		[&](unsigned slot) {
			if (stage.views[slot])
				stage.views[slot]->Release();
		});
}

// As for shader resources; only a bind with a window can be known to match, since the mirror leaves a whole buffer unknown.
void PendingBinds::DropRedundantConstantBuffers(Stage &stage, wchar_t shader_type, xxmi::d3d11::D3D11StateTracker &tracker)
{
	drop_redundant(shader_type, &stage.cb_dirty, CB_SLOT_COUNT,
		[&](xxmi::d3d11::Stage tracked, unsigned slot) {
			const ConstantBuffer &cb = stage.cbs[slot];
			return cb.region && tracker.IsConstantBufferBound(tracked, slot, cb.buffer, cb.first, cb.count);
		},
		[&](unsigned slot) {
			if (stage.cbs[slot].buffer)
				stage.cbs[slot].buffer->Release();
		});
}

// One call per contiguous run of dirty slots.
// Gaps are never filled in: that would need the slot's current binding,
// and a slot nobody recorded (IniParams at t120 by default) must stay as it is.
bool PendingBinds::FlushStage(Stage &stage, wchar_t shader_type, xxmi::d3d11::D3D11StateTracker &tracker, Setter setter)
{
	bool bound = false;

	DropRedundantShaderResources(stage, shader_type, tracker);

	unsigned first = xxmi::NextDirtySlot(stage.dirty, SLOT_COUNT, 0, true);

	while (first < SLOT_COUNT) {
		unsigned end = xxmi::NextDirtySlot(stage.dirty, SLOT_COUNT, first, false);

		setter(tracker, shader_type, first, end - first, &stage.views[first]);
		bound = true;

		first = xxmi::NextDirtySlot(stage.dirty, SLOT_COUNT, end, true);
	}

	return bound;
}

// One call per contiguous run of dirty slots that bind alike.
bool PendingBinds::FlushConstantBuffers(Stage &stage, wchar_t shader_type, xxmi::d3d11::D3D11StateTracker &tracker,
		ConstantBufferSetter cb_setter, ConstantBufferRegionSetter cb_region_setter)
{
	bool bound = false;

	DropRedundantConstantBuffers(stage, shader_type, tracker);

	unsigned first = xxmi::NextDirtySlot(&stage.cb_dirty, CB_SLOT_COUNT, 0, true);

	while (first < CB_SLOT_COUNT) {
		unsigned end = ConstantBufferRunEnd(stage, first);

		BindConstantBufferRun(stage, shader_type, tracker, first, end, cb_setter, cb_region_setter);
		bound = true;

		first = xxmi::NextDirtySlot(&stage.cb_dirty, CB_SLOT_COUNT, end, true);
	}

	return bound;
}

// Slots bound with and without a window are different calls, so a run ends where that changes.
unsigned PendingBinds::ConstantBufferRunEnd(const Stage &stage, unsigned first)
{
	unsigned end = first + 1;

	while (end < CB_SLOT_COUNT && (stage.cb_dirty >> end & 1) && stage.cbs[end].region == stage.cbs[first].region)
		end++;

	return end;
}

void PendingBinds::BindConstantBufferRun(const Stage &stage, wchar_t shader_type, xxmi::d3d11::D3D11StateTracker &tracker, unsigned first, unsigned end,
		ConstantBufferSetter cb_setter, ConstantBufferRegionSetter cb_region_setter)
{
	ID3D11Buffer *buffers[CB_SLOT_COUNT];
	UINT cb_first[CB_SLOT_COUNT];
	UINT cb_counts[CB_SLOT_COUNT];

	for (unsigned slot = first; slot < end; slot++) {
		buffers[slot - first] = stage.cbs[slot].buffer;
		cb_first[slot - first] = stage.cbs[slot].first;
		cb_counts[slot - first] = stage.cbs[slot].count;
	}

	if (stage.cbs[first].region)
		cb_region_setter(tracker, shader_type, first, end - first, buffers, cb_first, cb_counts);
	else
		cb_setter(tracker, shader_type, first, end - first, buffers);
}

// The masks are cleared before the references go,
// so a release that ends up back here finds nothing left to release.
void PendingBinds::ReleaseStage(Stage &stage)
{
	uint64_t released[MASK_WORDS];
	uint64_t cb_released = stage.cb_dirty;

	for (unsigned i = 0; i < MASK_WORDS; i++) {
		released[i] = stage.dirty[i];
		stage.dirty[i] = 0;
	}
	stage.cb_dirty = 0;

	for (unsigned i = 0; i < MASK_WORDS; i++) {
		xxmi::ForEachSetBit(released[i], [&](unsigned bit) {
			ID3D11ShaderResourceView *view = stage.views[i * 64 + bit];
			if (view)
				view->Release();
		});
	}

	xxmi::ForEachSetBit(cb_released, [&](unsigned slot) {
		ID3D11Buffer *buffer = stage.cbs[slot].buffer;
		if (buffer)
			buffer->Release();
	});
}
