#pragma once

// Shared by the Hunting*.cpp files that make up the hunting key bindings.

#include "Hunting.h"

bool ReloadShader(wchar_t *shaderPath, wchar_t *fileName, xxmi::d3d11::D3D11Device *device, std::string *errText);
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
