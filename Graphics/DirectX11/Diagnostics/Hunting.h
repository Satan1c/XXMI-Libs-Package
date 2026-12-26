#pragma once

#include "Graphics/DirectX11/D3D11Device.h"
#include "Core/ShaderIncludeList.h"

// Hunting
//  This code is to implement the Hunting mechanism as a separate compilation from the main wrapper code.
//  It implements all the shader management based on user input via key presses from Input.


// Custom #include handler used to track which shaders need to be reloaded after an included file is modified
class MigotoIncludeHandler : public ID3DInclude
{
	std::vector<std::string> dir_stack;
	xxmi::core::ShaderIncludeList included_files;

	void push_dir(const char *path);
	void record_file(const std::string &path, const void *content, size_t size);
public:
	MigotoIncludeHandler(const char *path);

	const xxmi::core::ShaderIncludeList &files() const { return included_files; }

	STDMETHOD(Open)(D3D_INCLUDE_TYPE IncludeType, LPCSTR pFileName, LPCVOID pParentData, LPCVOID *ppData, UINT *pBytes);
	STDMETHOD(Close)(LPCVOID pData);
};

// The source name to give D3DCompile and MigotoIncludeHandler for the shader at this path.
std::string ShaderSourceName(const std::wstring &path);

void TimeoutHuntingBuffers();
void ParseHuntingSection();
void DumpUsage(const wchar_t *dir);

void RegisterVisitedIndexBuffer(uint32_t hash);
void RegisterVisitedVertexBuffer(uint32_t hash, uint32_t slot_id);
void PurgeStaleVisitedBufferHashes(const xxmi::d3d11::D3D11Device* device);

// Shared by the Hunting*.cpp files that make up the hunting key bindings.


bool ReloadShader(UINT64 hash, wchar_t *shaderPath, wchar_t *fileName, xxmi::d3d11::D3D11Device *device, std::string *errText, bool *createFailed = nullptr);
bool shader_already_dumped(UINT64 hash, const char *type);
void CopyToFixes(UINT64 hash);

void ReloadFixes(void *private_data);
void NextVertexBuffer(void *private_data);
void PrevVertexBuffer(void *private_data);
void NextVertexBufferSlot(void *private_data);
void PrevVertexBufferSlot(void *private_data);
void NextIndexBuffer(void *private_data);
void PrevIndexBuffer(void *private_data);
void NextPixelShader(void *private_data);
void PrevPixelShader(void *private_data);
void NextVertexShader(void *private_data);
void PrevVertexShader(void *private_data);
void NextComputeShader(void *private_data);
void PrevComputeShader(void *private_data);
void NextGeometryShader(void *private_data);
void PrevGeometryShader(void *private_data);
void NextDomainShader(void *private_data);
void PrevDomainShader(void *private_data);
void NextHullShader(void *private_data);
void PrevHullShader(void *private_data);
void NextRenderTarget(void *private_data);
void PrevRenderTarget(void *private_data);
void MarkVertexBuffer(void *private_data);
void MarkIndexBuffer(void *private_data);
void MarkPixelShader(void *private_data);
void MarkVertexShader(void *private_data);
void MarkComputeShader(void *private_data);
void MarkGeometryShader(void *private_data);
void MarkDomainShader(void *private_data);
void MarkHullShader(void *private_data);
void MarkRenderTarget(void *private_data);
