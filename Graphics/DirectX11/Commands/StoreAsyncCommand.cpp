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
	CommandListState *state = &dynamic_cast<CommandListState &>(execution_context);

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	if (state->mOrigContext1->GetType() == D3D11_DEVICE_CONTEXT_DEFERRED) {
		WarnOnce(Problem::DEFERRED_CONTEXT, L"a deferred context cannot read from the GPU, so nothing is read there");
		return;
	}

	ring.UseContext(state->mOrigDevice1, state->mOrigContext1);

	WriteFinishedCopy(state);

	if (ring.IsFull()) {
		COMMAND_LIST_LOG(state, "  every copy is still pending, skipping this one\n");
		return;
	}

	RecordCopy(state);
}

bool StoreAsyncCommand::optimise(xxmi::d3d11::D3D11Device *device)
{
	bool ret = optimise_command_list_expression(*offset_expression);

	if (pool_var.pool_dynamic_index_expression)
		ret = optimise_command_list_expression(*pool_var.pool_dynamic_index_expression) || ret;

	return optimise_range_bounds(pool_var) || ret;
}

bool StoreAsyncCommand::WritesRange() const
{
	return pool_var.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE_VARIABLE;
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

CommandListVariable *StoreAsyncCommand::TargetVariable(CommandListState *state, const float index, const unsigned element)
{
	if (var)
		return var;

	if (!WritesRange() && !pool_var.pool_dynamic_index_expression)
		return pool_var.GetPoolVariable(state, true);

	// GetVariable(id, template_lookup, use_ring_index, is_assignment):
	return pool_var.custom_resource_pool->GetVariable(index + static_cast<float>(element), false, WritesRange(), true);
}

void StoreAsyncCommand::WriteFinishedCopy(CommandListState *state)
{
	const HRESULT hr = ring.Poll(&finished);

	if (FAILED(hr)) {
		DropRing(hr);
		return;
	}

	if (hr == S_FALSE)
		return;

	for (unsigned i = 0; i < finished.request.value_count; i++)
		TargetVariable(state, finished.request.target_index, i)->fval = finished.values[i];
}

ComPtr<ID3D11Buffer> StoreAsyncCommand::GetSourceBuffer(CommandListState *state)
{
	ResourceCopyInfo info;
	ComPtr<ID3D11Resource> resource;
	resource.Attach(src.GetResource(state, &info));

	if (info.view)
		info.view->Release();

	if (!resource) {
		WarnOnce(Problem::NO_SOURCE, L"the source is empty, so the targets keep their values");
		return nullptr;
	}

	ComPtr<ID3D11Buffer> buffer;

	if (FAILED(resource.As(&buffer)))
		WarnOnce(Problem::NOT_A_BUFFER, L"the source is not a buffer, so the targets keep their values");

	return buffer;
}

void StoreAsyncCommand::RecordCopy(CommandListState *state)
{
	const ComPtr<ID3D11Buffer> buffer = GetSourceBuffer(state);
	if (!buffer)
		return;

	float target_index;
	unsigned value_count;

	if (!ResolveTarget(state, &target_index, &value_count))
		return;

	D3D11_BUFFER_DESC desc = {};
	buffer->GetDesc(&desc);

	const UINT64 byte_offset = static_cast<UINT64>(xxmi::uint_from_float(offset_expression->evaluate(state))) * sizeof(float);

	if (xxmi::readable_value_count(desc.ByteWidth, byte_offset, value_count) < value_count) {
		WarnOnce(Problem::PAST_THE_END, L"the read goes past the end of the source, so the targets keep their values");
		return;
	}

	const HRESULT hr = ring.Copy(buffer.Get(), static_cast<UINT>(byte_offset), value_count, target_index);

	if (FAILED(hr))
		DropRing(hr);
}

void StoreAsyncCommand::DropRing(const HRESULT hr)
{
	ring.Drop();

	wchar_t text[96];
	_snwprintf_s(text, _TRUNCATE, L"reading back failed (hr=0x%08lX), so the targets keep their values", static_cast<unsigned long>(hr));
	WarnOnce(Problem::D3D11_ERROR, text);
}

void StoreAsyncCommand::WarnOnce(const Problem problem, const wchar_t *text)
{
	const auto bit = static_cast<unsigned>(problem);

	if (!(warned_problems.fetch_or(bit) & bit))
		LogWarningW(L"%ls: %ls\n", ini_line.c_str(), text);
}
