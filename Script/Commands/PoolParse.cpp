#include "PoolParse.h"

#include "../../Core/State/CoreState.h"
#include "../../Core/Variables/PoolVariableSnapshot.h"
#include "../../Core/Variables/VariableStorage.h"
#include "../Expressions/ExpressionParser.h"
#include "CompoundError.h"
#include "ExpressionParse.h"
#include "PoolSpecs.h"
#include "SectionLookup.h"

using std::wstring;

namespace xxmi {

namespace {

// Text kept as the original format string printed it: no space after the "@".
void WarnDeepPoolCopy(ParseEnvironment &environment, const ParsedResourceTarget &dst, const ParsedResourceTarget &src,
		const wchar_t *section, const wstring *ini_namespace)
{
	environment.Warn(L"Cannot copy `" + environment.PoolName(*src.pool) + L"` to `" + environment.PoolName(*dst.pool)
			+ L"` (deep `copy` is not supported)\n - [" + section + L"] @[" + *ini_namespace + L"]\n", false);
}

// Makes the source pool carry the flags of the destination, now and for what is parsed later.
bool LinkSourcePool(const wchar_t *section, const wstring *ini_namespace, const ParsedResourceTarget &dst,
		const ParsedResourceTarget &src, ResourceCopyOptions *options, ParseEnvironment &environment)
{
	if (!src.pool || !dst.pool)
		return false;

	if (!(*options & ResourceCopyOptions::COPY_TYPE_MASK)) {
		// Pool can be copied only to another pool, prefer proxy mode by default.
		*options |= ResourceCopyOptions::REFERENCE;
	} else if (*options & ResourceCopyOptions::COPY) {
		WarnDeepPoolCopy(environment, dst, src, section, ini_namespace);
		return false;
	}

	BackendResource *from = environment.PoolTemplateResource(*src.pool);
	BackendResource *to = environment.PoolTemplateResource(*dst.pool);
	if (!from || !to)
		return false;

	environment.PropagatePoolFlags(*src.pool, *dst.pool);
	environment.DeferBindFlagsPropagation(*from, *to);

	return true;
}

// Persistent user config may only assign pool variables if the pool still has persistent variables enabled.
// A variable of a pool that lost "pool_persist_variables" since the previous load counts as unknown,
// so its stale value reaches HandleUnknownPersistentSettings().
bool IsKnownPoolVariable(const ParsedResourceTarget &dst, bool loading_user_config, ParseEnvironment &environment)
{
	if (!dst.pool)
		return false;

	return !loading_user_config || environment.PoolPersistsVariables(*dst.pool);
}

void RememberUnknownPoolVariable(const wchar_t *key, const wstring &value)
{
	float parsed;
	size_t length;

	if (ParseFloatToken(value, parsed, length))
		RegisterUnknownSetting(key, parsed);
}

std::unique_ptr<Expression> ParseValue(const wstring &value, const wstring *ini_namespace, VariableScope *scope,
		const CompoundAssignment *compound, ParseEnvironment &environment)
{
	if (compound)
		return ParseCompoundCommandExpression(environment, *compound, value, ini_namespace, scope);

	return ParseCommandExpression(environment, value, ini_namespace, scope);
}

}

std::unique_ptr<ScriptCommand> ParsePoolCopyOperation(const wchar_t *section, const wstring *ini_namespace,
		ParsedResourceTarget &&dst, ParsedResourceTarget &&src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory)
{
	switch (src.spec.type) {
		case ResourceCopyTargetType::POOL:
			if (!LinkSourcePool(section, ini_namespace, dst, src, &options, environment))
				return nullptr;
			break;

		case ResourceCopyTargetType::EMPTY:
			break;

		default:
			return nullptr;
	}

	PoolCopySpec spec;
	spec.dst = std::move(dst);
	spec.src = std::move(src);
	spec.options = options;

	return factory.CreatePoolCopy(std::move(spec));
}

std::unique_ptr<ScriptCommand> ParsePoolVariableOperation(const wchar_t *section, const wchar_t *key,
		const wstring &value, const wstring *ini_namespace, VariableScope *scope,
		const CompoundAssignment *compound, ParsedResourceTarget &&dst, ParseEnvironment &environment,
		CommandFactory &factory)
{
	const bool loading_user_config = *ini_namespace == core_state().config.user_config;

	if (!IsKnownPoolVariable(dst, loading_user_config, environment)) {
		if (loading_user_config)
			RememberUnknownPoolVariable(key, value);
		if (compound)
			ReportCompoundError(environment, L"Unknown compound assignment target", compound->line, section, ini_namespace);
		return nullptr;
	}

	if (value.empty())
		return nullptr;

	PoolVariableSpec spec;
	spec.expression = ParseValue(value, ini_namespace, scope, compound, environment);
	if (!spec.expression)
		return nullptr;

	spec.dst = std::move(dst);

	return factory.CreatePoolVariableOperation(std::move(spec));
}

std::unique_ptr<ScriptCommand> ParseCompoundPoolVariable(const wchar_t *section, const CompoundAssignment &compound,
		const wstring &rhs, const wstring *ini_namespace, VariableScope *scope, ParseEnvironment &environment,
		CommandFactory &factory)
{
	ParsedResourceTarget dst;

	// As in the resource copy directive,
	// an unresolved pool variable still parses as VARIABLE,
	// and the pool variable operation rejects or records it:
	const bool parsed = ParseResourceTarget(compound.target.c_str(), false, ini_namespace, scope, true, true, environment, &dst);

	if (!parsed && dst.spec.evaluation_mode != ResourceCopyTargetEvaluationMode::VARIABLE) {
		ReportCompoundError(environment, L"Unknown compound assignment target", compound.line, section, ini_namespace);
		return nullptr;
	}

	if (dst.spec.evaluation_mode != ResourceCopyTargetEvaluationMode::VARIABLE) {
		ReportCompoundError(environment, L"Compound assignment target must be a single pool variable, not [*] or a range",
				compound.line, section, ini_namespace);
		return nullptr;
	}

	std::unique_ptr<ScriptCommand> command = ParsePoolVariableOperation(section, compound.target.c_str(), rhs,
			ini_namespace, scope, &compound, std::move(dst), environment, factory);
	if (command)
		command->ini_line = L"[" + wstring(section) + L"] " + compound.line;

	return command;
}

std::unique_ptr<ScriptCommand> ParsePoolVariableBinding(ParsedResourceTarget &dst, const wstring &value,
		const wstring *ini_namespace, ParseEnvironment &environment, CommandFactory &factory)
{
	if (dst.spec.type != ResourceCopyTargetType::SHADER_RESOURCE
		|| dst.spec.evaluation_mode != ResourceCopyTargetEvaluationMode::RESOURCE
		|| dst.slot_expression || !core::IsPoolBindingValue(value))
		return nullptr;

	BackendObject *pool = FindBySectionName(environment, value.substr(1), ini_namespace, nullptr,
			[&environment](const wstring &key) { return environment.FindPool(key); });
	if (!pool)
		return nullptr;

	PoolBindingSpec spec;
	spec.dst = std::move(dst);
	spec.pool = pool;

	return factory.CreateBindPoolVariables(std::move(spec));
}

}
