#pragma once

#include "../Commands/CommandList.h"
#include <string>

bool ParseCommandListLine(const wchar_t *ini_section,
		const wchar_t *lhs, std::wstring *rhs, std::wstring *raw_line,
		CommandList *command_list,
		CommandList *explicit_command_list,
		CommandList *pre_command_list,
		CommandList *post_command_list,
		const std::wstring *ini_namespace);
bool ParseCommandListLine(const wchar_t *ini_section,
		const wchar_t *lhs, const wchar_t *rhs, std::wstring *raw_line,
		CommandList *command_list,
		const std::wstring *ini_namespace);
void ParseCommandList(const wchar_t *id,
		CommandList *pre_command_list, CommandList *post_command_list,
		const wchar_t *whitelist[], bool register_command_lists=true);
void ParseConstantsSection();
void EnumerateCustomShaderSections();
void ParseCustomShaderSections();
void EnumerateExplicitCommandListSections();
void ParseExplicitCommandListSections();
void LoadCommandListGlobals();
void LoadPresentCommandListGlobals();
void LoadClearRtvCommandListGlobals();
void LoadClearDsvCommandListGlobals();
void LoadClearUavUintCommandListGlobals();
void LoadClearUavFloatCommandListGlobals();
