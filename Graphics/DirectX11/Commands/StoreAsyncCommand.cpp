// Include before util.h (or any header that includes util.h),
// to get pretty version of LockResourceCreationMode:
#include "Platform/Windows/Os/lock.h"
#include "Graphics/DirectX11/Commands/StoreAsyncCommand.h"
#include "Graphics/DirectX11/D3D11Context.h"
#include "Graphics/DirectX11/Commands/CommandListInternal.h"
#include "Core/Values.h"

using Microsoft::WRL::ComPtr;

void StoreAsyncCommand::run(xxmi::ExecutionContext &execution_context)
{
	CommandListState *state = EnterD3D11Command(execution_context, keeps_binds);

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	if (state->mOrigContext1->GetType() == D3D11_DEVICE_CONTEXT_DEFERRED) {
		WarnOnce({ Problem::DEFERRED_CONTEXT, L"a deferred context cannot read from the GPU, so nothing is read there" });
		return;
	}

	const std::shared_ptr<D3D11ReadbackRing> ring = GetRing(state);
	ring->UseContext(state->mOrigDevice1, state->mOrigContext1);

	std::optional<Warning> warning = WriteFinishedCopy(state, *ring);
	const bool is_full = ring->IsFull();

	if (!warning && !is_full)
		warning = RecordCopy(state, *ring);

	if (is_full)
		COMMAND_LIST_LOG(state, "  every copy is still pending, skipping this one\n");

	if (warning)
		WarnOnce(*warning);
}

bool StoreAsyncCommand::optimise(xxmi::d3d11::D3D11Device *device)
{
	bool ret = optimise_command_list_expression(*offset_expression);

	if (pool_var.pool_dynamic_index_expression)
		ret = optimise_command_list_expression(*pool_var.pool_dynamic_index_expression) || ret;

	return optimise_range_bounds(pool_var) || ret;
}

std::shared_ptr<D3D11ReadbackRing> StoreAsyncCommand::GetRing(CommandListState *state)
{
	std::shared_ptr<D3D11ReadbackRing> ring = state->mContext->mReadbackRings.Find(this);
	if (ring)
		return ring;

	ring = std::make_shared<D3D11ReadbackRing>();
	state->mContext->mReadbackRings.Add(this, ring);

	const std::lock_guard lock(rings_mutex);
	rings.push_back(ring);

	return ring;
}

bool StoreAsyncCommand::ResolveTarget(CommandListState *state, float *index, unsigned *count)
{
	*index = 0;
	*count = 1;

	if (WritesRange()) {
		int first = 0;

		if (!pool_var.ResolveRange(state, &first, count))
			return false;

		*index = static_cast<float>(first);
		return true;
	}

	if (pool_var.pool_dynamic_index_expression)
		*index = pool_var.pool_dynamic_index_expression->evaluate(state);

	return true;
}

void StoreAsyncCommand::WriteTarget(CommandListState *state, const float index, const unsigned element, const float value)
{
	if (var) {
		var->fval = value;
		return;
	}

	if (WritesRange()) {
		RangeVariable(static_cast<int>(index), element)->fval = value;
		return;
	}

	if (!pool_var.pool_dynamic_index_expression)
		return pool_var.WritePoolVariable(state, value);

	// GetVariable(id, template_lookup, use_ring_index, is_assignment):
	pool_var.custom_resource_pool->GetVariable(index, false, false, true)->fval = value;
}

std::optional<StoreAsyncCommand::Warning> StoreAsyncCommand::WriteFinishedCopy(CommandListState *state, D3D11ReadbackRing &ring)
{
	const HRESULT hr = ring.Poll();

	if (FAILED(hr))
		return DropRing(ring, hr);

	if (hr == S_FALSE)
		return std::nullopt;

	const Readback &finished = ring.Finished();

	for (unsigned i = 0; i < finished.request.value_count; i++)
		WriteTarget(state, finished.request.target_index, i, finished.values[i]);

	return std::nullopt;
}

std::optional<StoreAsyncCommand::Warning> StoreAsyncCommand::GetSourceBuffer(CommandListState *state, ComPtr<ID3D11Buffer> *buffer)
{
	ResourceCopyInfo info;
	ComPtr<ID3D11Resource> resource;
	resource.Attach(src.GetResource(state, &info));

	if (info.view)
		info.view->Release();

	if (!resource)
		return Warning{ Problem::NO_SOURCE, L"the source is empty, so the targets keep their values" };

	if (FAILED(resource.As(buffer)))
		return Warning{ Problem::NOT_A_BUFFER, L"the source is not a buffer, so the targets keep their values" };

	return std::nullopt;
}

std::optional<StoreAsyncCommand::Warning> StoreAsyncCommand::RecordCopy(CommandListState *state, D3D11ReadbackRing &ring)
{
	ComPtr<ID3D11Buffer> buffer;

	if (const std::optional<Warning> warning = GetSourceBuffer(state, &buffer))
		return warning;

	float target_index;
	unsigned value_count;

	if (!ResolveTarget(state, &target_index, &value_count))
		return std::nullopt;

	D3D11_BUFFER_DESC desc = {};
	buffer->GetDesc(&desc);

	const UINT64 byte_offset = EvaluateByteOffset(state);

	if (xxmi::readable_value_count(desc.ByteWidth, byte_offset, value_count) < value_count)
		return Warning{ Problem::PAST_THE_END, L"the read goes past the end of the source, so the targets keep their values" };

	const HRESULT hr = ring.Copy(buffer.Get(), static_cast<UINT>(byte_offset), value_count, target_index);

	if (FAILED(hr))
		return DropRing(ring, hr);

	return std::nullopt;
}

StoreAsyncCommand::Warning StoreAsyncCommand::DropRing(D3D11ReadbackRing &ring, const HRESULT hr)
{
	ring.Drop();

	return { Problem::D3D11_ERROR, L"reading back failed", hr };
}

void StoreAsyncCommand::WarnOnce(const Warning &warning)
{
	const auto bit = static_cast<unsigned>(warning.problem);

	if (warned_problems.fetch_or(bit) & bit)
		return;

	if (FAILED(warning.hr))
		LogWarningW(L"%ls: %ls (hr=0x%08lX), so the targets keep their values\n", ini_line.c_str(), warning.text, static_cast<unsigned long>(warning.hr));
	else
		LogWarningW(L"%ls: %ls\n", ini_line.c_str(), warning.text);
}
