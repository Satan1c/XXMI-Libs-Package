#pragma once

// Helpers shared by CommandListAssignmentParse.cpp and the plain parsers in CommandList.cpp.

#include "CommandList.h"

bool ParseExpressionOrCompound(CommandListExpression &expression, const wstring *val,
		const wstring *ini_namespace, CommandListScope *scope, const xxmi::CompoundAssignment *compound);

bool log_compound_error(const wchar_t *reason, const wstring &line, const wchar_t *section, const wstring *ini_namespace);
wstring format_ini_line(const wchar_t *section, const wstring &plain_line, const xxmi::CompoundAssignment *compound);
std::wstring FormatLogFloat(float value);
void finalise_command(CommandListCommand *command);

CommandListCommand* parse_pool_variable_operation(
	const wchar_t *section, ResourceCopyTarget& dst, wstring *val, CommandList *command_list, const wstring *ini_namespace, const wchar_t* key,
	const xxmi::CompoundAssignment *compound = nullptr
);

bool ParseIndexedIniParamAssignment(const wchar_t *section, const wchar_t *key, size_t open,
		wstring *val, CommandList *command_list, const wstring *ini_namespace,
		const xxmi::CompoundAssignment *compound);
