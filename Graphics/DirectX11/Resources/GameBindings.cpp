#include "Graphics/DirectX11/Resources/GameBindings.h"

#include "Core/BoundSlots.h"

using xxmi::d3d11::Stage;

#pragma region Recording

void GameBindings::SetShaderResources(const Stage stage, const UINT first, const UINT count,
		ID3D11ShaderResourceView *const *views)
{
	stages[static_cast<unsigned>(stage)].shader_resources.Set(first, count, [=](const unsigned i) {
		return ComPtr<ID3D11ShaderResourceView>(views ? views[i] : nullptr);
	});
}

void GameBindings::SetConstantBuffers(const Stage stage, const UINT first, const UINT count,
		ID3D11Buffer *const *buffers, const UINT *cb_first, const UINT *cb_counts)
{
	if (!xxmi::RangeFits(first, count, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT))
		return;

	// D3D11 drops a call with an invalid window, so the slots keep what they had.
	if (cb_first && cb_counts
		&& !xxmi::ValidConstantBufferWindows(count, cb_first, cb_counts, D3D11_REQ_CONSTANT_BUFFER_ELEMENT_COUNT))
		return;

	stages[static_cast<unsigned>(stage)].constant_buffers.Set(first, count, [=](const unsigned i) {
		if (!buffers || !buffers[i])
			return ConstantBuffer{};

		return ConstantBuffer{ buffers[i], cb_first ? cb_first[i] : 0, cb_counts ? cb_counts[i] : 0 };
	});
}

void GameBindings::SetVertexBuffers(const UINT first, const UINT count, ID3D11Buffer *const *buffers,
		const UINT *strides, const UINT *offsets)
{
	vertex_buffers.Set(first, count, [=](const unsigned i) {
		if (!buffers || !buffers[i])
			return VertexBuffer{};

		return VertexBuffer{ buffers[i], strides ? strides[i] : 0, offsets ? offsets[i] : 0 };
	});
}

void GameBindings::SetIndexBuffer(ID3D11Buffer *buffer, const DXGI_FORMAT format, const UINT offset)
{
	index_buffer = buffer ? IndexBuffer{ buffer, format, offset } : IndexBuffer{};
}

#pragma endregion

#pragma region Reading

void GameBindings::GetShaderResources(const Stage stage, const UINT first, const UINT count,
		ID3D11ShaderResourceView **views) const
{
	const auto &table = stages[static_cast<unsigned>(stage)].shader_resources;

	for (UINT i = 0; i < count; i++)
		table.Get(first + i).CopyTo(&views[i]);
}

void GameBindings::GetConstantBuffers(const Stage stage, const UINT first, const UINT count,
		ID3D11Buffer **buffers, UINT *cb_first, UINT *cb_counts) const
{
	const auto &table = stages[static_cast<unsigned>(stage)].constant_buffers;

	for (UINT i = 0; i < count; i++) {
		const ConstantBuffer &bound = table.Get(first + i);

		bound.buffer.CopyTo(&buffers[i]);
		cb_first[i] = bound.first;
		cb_counts[i] = bound.count;
	}
}

void GameBindings::GetVertexBuffer(const UINT slot, ID3D11Buffer **buffer, UINT *stride, UINT *offset) const
{
	const VertexBuffer &bound = vertex_buffers.Get(slot);

	bound.buffer.CopyTo(buffer);
	*stride = bound.stride;
	*offset = bound.offset;
}

void GameBindings::GetIndexBuffer(ID3D11Buffer **buffer, DXGI_FORMAT *format, UINT *offset) const
{
	index_buffer.buffer.CopyTo(buffer);
	*format = index_buffer.format;
	*offset = index_buffer.offset;
}

#pragma endregion

#pragma region Releasing

void GameBindings::ReleaseViewsOf(ID3D11Resource *resource)
{
	const auto is_view_of_resource = [resource](const ComPtr<ID3D11ShaderResourceView> &view) {
		if (!view)
			return false;

		ComPtr<ID3D11Resource> viewed;
		view->GetResource(&viewed);

		return viewed.Get() == resource;
	};

	for (StageBindings &stage : stages)
		stage.shader_resources.ClearIf(is_view_of_resource);
}

void GameBindings::Clear()
{
	for (StageBindings &stage : stages) {
		stage.shader_resources.Clear();
		stage.constant_buffers.Clear();
	}

	vertex_buffers.Clear();
	index_buffer = IndexBuffer{};
}

#pragma endregion
