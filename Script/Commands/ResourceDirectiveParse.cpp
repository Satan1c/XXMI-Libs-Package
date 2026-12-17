#include "ResourceDirectiveParse.h"

#include "CommandListInsertion.h"
#include "FilterCopyParse.h"
#include "LayoutParse.h"
#include "PoolParse.h"
#include "ResourceCopyParse.h"
#include "ResourceTargetParse.h"
#include "SlotParse.h"

using std::wstring;

namespace xxmi {

namespace {

struct DirectiveLine {
	const wchar_t *section;
	const wchar_t *key;
	const wstring &value;
	const wstring *ini_namespace;
	VariableScope *scope;
	ParseEnvironment &environment;
	CommandFactory &factory;
};

bool IsSlotRange(const ParsedResourceTarget &target)
{
	return target.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::SLOT_RANGE;
}

bool IsPoolRange(const ParsedResourceTarget &target)
{
	return target.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE;
}

std::unique_ptr<ScriptCommand> ParsePoolVariableDirective(const DirectiveLine &line, ParsedResourceTarget &&dst)
{
	return ParsePoolVariableOperation(line.section, line.key, line.value, line.ini_namespace, line.scope, nullptr,
			std::move(dst), line.environment, line.factory);
}

// Chooses by the kinds of the two sides once the source is known.
std::unique_ptr<ScriptCommand> ParseOperationBySource(const DirectiveLine &line, ParsedResourceTarget &&dst,
		ParsedResourceTarget &&src, ResourceCopyOptions options)
{
	if (dst.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::SLOT_FILTER)
		return ParseSlotFilterOperation(line.section, line.ini_namespace, std::move(dst), std::move(src), options,
				line.environment, line.factory);

	if (IsSlotRange(dst) || IsSlotRange(src))
		return ParseSlotRangeOperation(line.section, line.ini_namespace, std::move(dst), std::move(src), options,
				line.environment, line.factory);

	if (IsPoolRange(dst) || IsPoolRange(src))
		return ParsePoolRangeOperation(line.section, line.ini_namespace, std::move(dst), std::move(src), options,
				line.environment, line.factory);

	switch (src.spec.type) {
	case ResourceCopyTargetType::VARIABLE:
		// Only legal when the destination is a pool variable, which the caller has already diverted.
		return nullptr;

	case ResourceCopyTargetType::POOL:
		if (dst.spec.type != ResourceCopyTargetType::POOL)
			return nullptr;
		return ParsePoolCopyOperation(line.section, line.ini_namespace, std::move(dst), std::move(src), options,
				line.environment, line.factory);

	case ResourceCopyTargetType::EMPTY:
		// "PoolFoo = null", "PoolFoo[*] = null" and "$PoolFoo[*] = null" reset a pool; "ResourceFoo = null" a resource.
		if (dst.spec.type == ResourceCopyTargetType::POOL)
			return ParsePoolCopyOperation(line.section, line.ini_namespace, std::move(dst), std::move(src), options,
					line.environment, line.factory);
		break;

	default:
		break;
	}

	return ParseResourceCopyOperation(line.section, line.ini_namespace, std::move(dst), std::move(src), options,
			line.environment, line.factory);
}

std::unique_ptr<ScriptCommand> ParseCopyDirective(const DirectiveLine &line, ParsedResourceTarget &&dst)
{
	std::unique_ptr<ScriptCommand> binding = ParsePoolVariableBinding(dst, line.value, line.ini_namespace,
			line.environment, line.factory);
	if (binding)
		return binding;

	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;
	if (!ParseResourceCopySource(line.section, line.key, line.value, line.ini_namespace, line.scope, line.environment,
			&src, &options))
		return nullptr;

	return ParseOperationBySource(line, std::move(dst), std::move(src), options);
}

std::unique_ptr<ScriptCommand> ParseOperationByDestination(const DirectiveLine &line, ParsedResourceTarget &&dst)
{
	switch (dst.spec.evaluation_mode) {
	case ResourceCopyTargetEvaluationMode::LAYOUT_ELEMENT_FORMAT:
	case ResourceCopyTargetEvaluationMode::LAYOUT_ELEMENT_OFFSET:
		return ParseLayoutElementOperation(line.section, line.ini_namespace, std::move(dst), line.value,
				line.environment, line.factory);

	case ResourceCopyTargetEvaluationMode::VARIABLE:
		return ParsePoolVariableDirective(line, std::move(dst));

	case ResourceCopyTargetEvaluationMode::POOL_FULL_RANGE_VARIABLE:
		// "null" is a pool reset, which the generic copy parser handles.
		if (line.value != L"null")
			return ParsePoolVariableDirective(line, std::move(dst));
		[[fallthrough]];

	default:
		return ParseCopyDirective(line, std::move(dst));
	}
}

bool AddToList(ParseEnvironment &environment, std::unique_ptr<ScriptCommand> operation, ScriptProgram &list,
		const wchar_t *section, const wchar_t *key, const wstring &value)
{
	if (!operation)
		return false;

	return AddCommandToList(environment, std::move(operation), {nullptr, &list, nullptr, nullptr}, section, key, &value);
}

}

bool ParseResourceCopyTargetDirective(const wchar_t *section, const wchar_t *key, const wstring &value,
		const wstring *ini_namespace, ScriptProgram &list, ParseEnvironment &environment, CommandFactory &factory)
{
	const DirectiveLine line{section, key, value, ini_namespace, list.scope, environment, factory};

	ParsedResourceTarget dst;

	// A pool variable target fails the target parse but is still the line's destination.
	if (!ParseResourceTarget(key, false, ini_namespace, list.scope, true, true, environment, &dst)
			&& dst.spec.evaluation_mode != ResourceCopyTargetEvaluationMode::VARIABLE)
		return false;

	return AddToList(environment, ParseOperationByDestination(line, std::move(dst)), list, section, key, value);
}

bool ParseResourceFilterTargetDirective(const wchar_t *section, const wchar_t *key, const wstring &value,
		const wstring *ini_namespace, ScriptProgram &list, ParseEnvironment &environment, CommandFactory &factory)
{
	return AddToList(environment, ParseFilterTargetDirective(section, key, value, ini_namespace, list.scope, environment, factory),
			list, section, key, value);
}

}
