#pragma once

#include "../Commands/CommandList.h"

void ParseBlendState(CustomShader *shader, const wchar_t *section);
void ParseDepthStencilState(CustomShader *shader, const wchar_t *section);
void ParseRSState(CustomShader *shader, const wchar_t *section);
void ParseTopology(CustomShader *shader, const wchar_t *section);
void ParseSamplerState(CustomShader *shader, const wchar_t *section);
