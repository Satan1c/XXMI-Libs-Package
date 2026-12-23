#pragma once

#include <d3d11_1.h>
#include <wrl/client.h>

#include "Core/GameBindingTable.h"

// What the game last bound to the slots that INI files read as src-ps-t0, src-vb0 and so on.
// Only the hooked entry points of a context record here:
// the runtime binds through the original context, so its binds never show up.
//
// It holds a reference on everything recorded,
// and does not see what D3D11 unbinds by itself when a resource becomes an output.
class GameBindings {
public:
	GameBindings() = default;
	GameBindings(const GameBindings&) = delete;
	GameBindings& operator=(const GameBindings&) = delete;

	// Whether this is the letter of a stage: the functions below take no other.
	static bool HasStage(wchar_t shader_type);

	// These take what the D3D11 calls of the same names take: a null array empties its slots.
	void SetShaderResources(wchar_t shader_type, UINT first, UINT count, ID3D11ShaderResourceView *const *views);
	// Windows are given in constants of 16 bytes, and as null arrays when the buffers are bound whole.
	void SetConstantBuffers(wchar_t shader_type, UINT first, UINT count, ID3D11Buffer *const *buffers,
			const UINT *cb_first, const UINT *cb_counts);
	void SetVertexBuffers(UINT first, UINT count, ID3D11Buffer *const *buffers, const UINT *strides, const UINT *offsets);
	void SetIndexBuffer(ID3D11Buffer *buffer, DXGI_FORMAT format, UINT offset);

	// Everything comes back AddRef'd, null for a slot that is empty.
	void GetShaderResources(wchar_t shader_type, UINT first, UINT count, ID3D11ShaderResourceView **views) const;
	// A buffer bound whole comes back with both at 0, as from SlotCache.
	void GetConstantBuffers(wchar_t shader_type, UINT first, UINT count, ID3D11Buffer **buffers,
			UINT *cb_first, UINT *cb_counts) const;
	void GetVertexBuffer(UINT slot, ID3D11Buffer **buffer, UINT *stride, UINT *offset) const;
	void GetIndexBuffer(ID3D11Buffer **buffer, DXGI_FORMAT *format, UINT *offset) const;

	// Empties every t slot that holds a view of this resource.
	void ReleaseViewsOf(ID3D11Resource *resource);
	void Clear();

private:
	template <typename T>
	using ComPtr = Microsoft::WRL::ComPtr<T>;

	struct ConstantBuffer {
		ComPtr<ID3D11Buffer> buffer;
		UINT first = 0;
		UINT count = 0;
	};

	struct VertexBuffer {
		ComPtr<ID3D11Buffer> buffer;
		UINT stride = 0;
		UINT offset = 0;
	};

	struct IndexBuffer {
		ComPtr<ID3D11Buffer> buffer;
		DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
		UINT offset = 0;
	};

	struct Stage {
		xxmi::GameBindingTable<ComPtr<ID3D11ShaderResourceView>, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT> shader_resources;
		xxmi::GameBindingTable<ConstantBuffer, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT> constant_buffers;
	};

	static constexpr unsigned STAGE_COUNT = 6;

	Stage stages[STAGE_COUNT];
	xxmi::GameBindingTable<VertexBuffer, D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT> vertex_buffers;
	IndexBuffer index_buffer;

	static unsigned StageIndex(wchar_t shader_type);
};
