#pragma once

#include "D3D11ParseEnvironment.h"
#include "../D3D11ScriptBackend.h"
#include "../../../Core/Expressions/CommandListExpression.h"
#include "../../../Script/Commands/ArgumentReader.h"

class ResourceCopyTarget;

using xxmi::CommandListExpression;

using xxmi::SeparatorMode;

class CommandArgumentReader : public xxmi::ArgumentReader
{
public:
	using PeekMode = xxmi::ArgumentReader::PeekMode;

	CommandArgumentReader(const wchar_t* command, const std::wstring& input, const wchar_t* section, const std::wstring* ini_namespace, CommandListScope* scope) :
		ArgumentReader(command, input, section, ini_namespace, scope, xxmi::d3d11::GetD3D11ParseEnvironment())
	{
	}

	bool GetTarget(ResourceCopyTarget* out, bool is_source, PeekMode mode = PeekMode::Token, bool validate = true, bool allow_range = false);
	bool GetExpression(std::unique_ptr<CommandListExpression>* out);
};
