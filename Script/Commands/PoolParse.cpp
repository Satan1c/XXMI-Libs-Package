#include "Script/Commands/CommandParsers.h"
#include "Core/State/CoreState.h"
#include "Core/Variables/Variables.h"
#include "Script/Expressions/ExpressionParser.h"
#include "Script/Expressions/ExpressionLexer.h"
#include "Script/Commands/ParseEnvironment.h"
#include "Script/Commands/CommandSpecs.h"
#include "Script/Commands/TargetParse.h"
#include "Script/Commands/ArgumentReader.h"
#include "Core/Commands/ScriptCommands.h"
#include <cwchar>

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

	if (environment.PoolIsFilterIndexed(*src.pool) || environment.PoolIsFilterIndexed(*dst.pool)) {
		WarnLine(environment, ini_namespace, { L"A filter pool cannot be copied to or from another pool: store each entry with Pool[Filter.Name]" });
		return false;
	}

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

// Past the end of a pool that shrank since the previous load, a saved index would wrap onto a lower element.
bool IsSavedIndexInPool(const wchar_t *key, BackendObject &pool, const ParseEnvironment &environment)
{
	const wchar_t *bracket = wcsrchr(key, L'[');
	float index;
	size_t length;

	if (!bracket || !ParseFloatToken(bracket + 1, index, length))
		return true;

	return index < static_cast<float>(environment.PoolSize(pool));
}

// Persistent user config may only assign pool variables if the pool still has persistent variables enabled.
// A variable of a pool that lost "pool_persist_variables" since the previous load counts as unknown,
// so its stale value reaches HandleUnknownPersistentSettings().
bool IsKnownPoolVariable(const ParsedResourceTarget &dst, const wchar_t *key, const bool loading_user_config,
		const ParseEnvironment &environment)
{
	if (!dst.pool)
		return false;

	return !loading_user_config
			|| (environment.PoolPersistsVariables(*dst.pool) && IsSavedIndexInPool(key, *dst.pool, environment));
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

bool IsRangeDestination(const ParsedResourceTarget &dst)
{
	return dst.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE_VARIABLE;
}

}

// A value that is only one pool variable range copies it; any other value is a fill expression.
bool ParseRangeCopySource(const wchar_t *section, const wchar_t *key, const wstring &value, const wstring *ini_namespace,
		VariableScope *scope, ParseEnvironment &environment, ParsedResourceTarget *src)
{
	if (!ParseResourceTarget(value.c_str(), true, ini_namespace, scope, true, true, environment, src)
			|| !IsRangeDestination(*src)) {
		if (!src->rejected)
			WarnAtSection(environment, POOL_VARIABLE_RANGE_ERROR + wstring(key) + L" = " + value, section, ini_namespace);

		return false;
	}

	return true;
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

	if (!IsKnownPoolVariable(dst, key, loading_user_config, environment)) {
		if (loading_user_config)
			RememberUnknownPoolVariable(key, value);
		if (compound)
			ReportCompoundError(environment, L"Unknown compound assignment target", compound->line, section, ini_namespace);
		return nullptr;
	}

	// An operation on a rejected target would evaluate and store nothing.
	if (dst.rejected)
		return nullptr;

	if (value.empty())
		return nullptr;

	PoolVariableSpec spec;
	if (IsRangeDestination(dst) && IsPoolIndexRange(value)) {
		if (!ParseRangeCopySource(section, key, value, ini_namespace, scope, environment, &spec.src))
			return nullptr;
	} else if (compound && dst.pool_dynamic_index) {
		spec.expression = ParseCompoundRightHandSide(environment, *compound, value, ini_namespace, scope, spec.compound_operator);
		if (!spec.expression)
			return nullptr;
	} else if (compound || value != L"null") {
		spec.expression = ParseValue(value, ini_namespace, scope, compound, environment);
		if (!spec.expression)
			return nullptr;
	}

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

	if (dst.rejected)
		return nullptr;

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

	// The variables of a filter pool have no index to bind them by: the source parse rejects the line.
	if (!pool || environment.PoolIsFilterIndexed(*pool))
		return nullptr;

	PoolBindingSpec spec;
	spec.dst = std::move(dst);
	spec.pool = pool;

	return factory.CreateBindPoolVariables(std::move(spec));
}

}

using std::wstring;

namespace xxmi {

namespace {

// A null source has no filter, and so no name.
wstring FilterNameOf(const ParsedFilterTarget &target, const ParseEnvironment &environment)
{
	return target.filter ? environment.FilterName(*target.filter) : L"null";
}

// Text kept as the original format string printed it: no space after the "@".
void WarnFilterCopyUnsupported(const wchar_t *section, const wstring *ini_namespace, const wchar_t *option,
		const ParsedFilterTarget &dst, const ParsedFilterTarget &src, ParseEnvironment &environment)
{
	environment.Warn(L"WIP: Filter `" + wstring(option) + L"` is not supported (`" + FilterNameOf(dst, environment) + L" = "
			+ option + L" " + FilterNameOf(src, environment) + L"`)\n - [" + section + L"] @[" + *ini_namespace + L"]\n", false);
}

}

bool ParseFilterCopySource(const wchar_t *section, const wchar_t *key, const wstring &value,
		const wstring *ini_namespace, VariableScope *scope, ParseEnvironment &environment,
		ParsedFilterTarget *src, ResourceCopyOptions *options)
{
	wstring token;
	ResourceCopyOptions option;
	bool src_found = false;
	std::vector<wstring> unknown_words;

	ArgumentReader args(L"filter_copy", value, section, ini_namespace, scope, environment);

	while (args.PeekToken(&token))
	{
		if (args.GetEnum(ResourceCopyOptionNames, ResourceCopyOptions::INVALID, &option))
		{
			*options |= option;
			continue;
		}

		if (!src_found && args.GetParsedFilter(src, true, ArgumentReader::PeekMode::Token, true))
		{
			src_found = true;
			continue;
		}

		args.ConsumeToken();

		if (!args.Finished())
		{
			if (!args.ConsumeSeparator(SeparatorMode::Space))
				return args.Fail();
		}

		unknown_words.push_back(token);
	}

	if (WarnUnknownCopyWords(environment, unknown_words, src_found))
		*options |= ResourceCopyOptions::UNKNOWN;

	if (*options & ResourceCopyOptions::UNKNOWN) {
		environment.Warn(L"Filter copy source contains invalid options: \"" + wstring(key) + L" = " + value
				+ L"\"\n - [" + wstring(section) + L"] @ [" + *ini_namespace + L"]\n", false);
	}

	return src_found;
}

std::unique_ptr<ScriptCommand> ParseFilterCopyOperation(const wchar_t *section, const wstring *ini_namespace,
		const ParsedFilterTarget &dst, const ParsedFilterTarget &src, const ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory)
{
	// DST must be non-evaluatable filter target.
	if (dst.type != ResourceFilterTargetType::FILTER || dst.evaluation_mode != ResourceFilterTargetEvaluationMode::INVALID)
		return nullptr;

	// SRC must be non-evaluatable filter target or empty target.
	if (src.type == ResourceFilterTargetType::INVALID || src.evaluation_mode != ResourceFilterTargetEvaluationMode::INVALID)
		return nullptr;

	if (!(options & ResourceCopyOptions::REFERENCE) && (options & ResourceCopyOptions::COPY_TYPE_MASK)) {
		if (options & ResourceCopyOptions::COPY)
			WarnFilterCopyUnsupported(section, ini_namespace, L"copy", dst, src, environment);
		else if (options & ResourceCopyOptions::COPY_DESC)
			WarnFilterCopyUnsupported(section, ini_namespace, L"copy_desc", dst, src, environment);
		return nullptr;
	}

	FilterCopySpec spec;
	spec.dst = dst;
	spec.src = src;
	spec.options = options;
	spec.options |= ResourceCopyOptions::REFERENCE;

	return factory.CreateFilterCopy(std::move(spec));
}

std::unique_ptr<ScriptCommand> ParseFilterTargetDirective(const wchar_t *section, const wchar_t *key,
		const wstring &value, const wstring *ini_namespace, VariableScope *scope,
		ParseEnvironment &environment, CommandFactory &factory)
{
	ParsedFilterTarget dst;
	if (!ParseFilterTarget(key, false, ini_namespace, scope, environment, &dst))
		return nullptr;

	ParsedFilterTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;
	if (!ParseFilterCopySource(section, key, value, ini_namespace, scope, environment, &src, &options))
		return nullptr;

	// 1. Copy null to Filter (reset filter proxy mode).
	//   FilterFoo = null
	// 2. Copy Filter To Filter
	//
	//   FilterFoo = copy FilterFoo
	//   FilterFoo = ref FilterFoo
	return ParseFilterCopyOperation(section, ini_namespace, dst, src, options, environment, factory);
}

}

using std::wstring;

namespace xxmi {

namespace {

// Only a plain link to the resource is stored: no copy, view or bind option applies.
constexpr int Bits(ResourceCopyOptions option)
{
	return static_cast<int>(option);
}

constexpr int UNSUPPORTED_OPTIONS = Bits(ResourceCopyOptions::COPY_MASK) | Bits(ResourceCopyOptions::UNLESS_NULL)
		| Bits(ResourceCopyOptions::MONO) | Bits(ResourceCopyOptions::SET_VIEWPORT)
		| Bits(ResourceCopyOptions::NO_VIEW_CACHE) | Bits(ResourceCopyOptions::RAW_VIEW);

std::unique_ptr<ScriptCommand> RejectStore(ParseEnvironment &environment, const wstring *ini_namespace,
		const std::initializer_list<std::wstring_view> parts)
{
	WarnLine(environment, ini_namespace, parts);
	return nullptr;
}

bool IsStaticCustomResource(const ParsedResourceTarget &src)
{
	return src.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE
			&& src.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE
			&& !src.spec.pool_match && src.custom_resource;
}

}

std::unique_ptr<ScriptCommand> ParseFilterPoolStore(const wchar_t *section, const wstring *ini_namespace,
		ParsedResourceTarget &&dst, ParsedResourceTarget &&src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory)
{
	const wstring &pool_name = environment.PoolName(*dst.pool);

	FilterPoolStoreSpec spec;

	if (src.spec.type != ResourceCopyTargetType::EMPTY) {
		if (!IsStaticCustomResource(src))
			return RejectStore(environment, ini_namespace, { L"A filter pool stores a custom resource: write ", pool_name, L"[",
					environment.FilterName(*dst.pool_filter), L"] = ref Resource.Name, or null to remove it" });

		if (Bits(options) & UNSUPPORTED_OPTIONS)
			return RejectStore(environment, ini_namespace, { L"A filter pool stores a reference: use ref, not copy or other options" });

		if (!LinkReferenceFlags(section, ini_namespace, src, dst, environment))
			return nullptr;

		spec.resource = src.custom_resource;
	}

	spec.dst = std::move(dst);

	return factory.CreateFilterPoolStore(std::move(spec));
}

}

using std::wstring;

namespace xxmi {

namespace {

bool ReadDestination(ArgumentReader &args, StoreSpec &spec)
{
	wstring token;

	if (!args.PeekToken(&token, ArgumentReader::PeekMode::Argument))
		return false;

	if (!NamesPoolVariable(token))
		return args.GetVariable(spec.variable, false);

	// A pool variable, e.g. `$PoolFoo[$index]`, or a range of them, e.g. `$PoolFoo[$first:$last]`.
	spec.pool_variable.emplace();

	// A match cannot be written to: parsed as a destination, it is rejected with the form to use.
	const bool is_match = !token.ends_with(L']');

	return args.GetParsedTarget(&*spec.pool_variable, !is_match, ArgumentReader::PeekMode::Token, true, true);
}

bool ReadArguments(ArgumentReader &args, StoreSpec &spec)
{
	if (!ReadDestination(args, spec) || !args.ConsumeSeparator(SeparatorMode::Comma))
		return false;

	return args.GetParsedTarget(&spec.source, true) && args.ConsumeSeparator(SeparatorMode::Comma);
}

// False when a part does not parse, with the error already reported.
bool ReadStoreSpec(ArgumentReader &args, const wchar_t *section, StoreSpec &spec)
{
	if (!ReadArguments(args, spec))
		return args.Fail();

	if (!args.GetParsedExpression(&spec.offset))
		return false; // The expression parser already emitted its own syntax error.

	if (!args.Finished())
		return args.Fail();

	spec.section = section;

	return true;
}

// `$PoolFoo[]` names every variable of the pool, but not how many values to read.
bool IsWholePool(const ParsedResourceTarget &target)
{
	return target.spec.type == ResourceCopyTargetType::POOL && !IsRangeDestination(target);
}

bool RejectWholePool(const StoreSpec &spec, const wchar_t *command, const wchar_t *section, const wstring &value,
		const wstring *ini_namespace, ParseEnvironment &environment)
{
	if (!spec.pool_variable || !IsWholePool(*spec.pool_variable))
		return false;

	WarnAtSection(environment, command + (L" needs one variable or a range of them: " + value), section, ini_namespace);

	return true;
}

}

bool ParseStoreCommand(const wchar_t *section, const wchar_t *key, const wstring &value, const wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	ArgumentReader args(L"store", value, section, ini_namespace, lists.pre_list->scope, environment);
	StoreSpec spec;

	if (!ReadStoreSpec(args, section, spec))
		return false;

	if (RejectWholePool(spec, L"store", section, value, ini_namespace, environment))
		return false;

	// Without a cached copy of its source, store falls back to a GPU readback.
	environment.NoteCacheReadTarget(spec.source.spec);

	return AddCommandToList(environment, factory.CreateStore(std::move(spec)), PreListDefault(lists), section, key, &value);
}

bool ParseStoreAsyncCommand(const wchar_t *section, const wchar_t *key, const wstring &value, const wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	ArgumentReader args(L"store_async", value, section, ini_namespace, lists.pre_list->scope, environment);
	StoreSpec spec;

	if (!ReadStoreSpec(args, section, spec))
		return false;

	if (RejectWholePool(spec, L"store_async", section, value, ini_namespace, environment))
		return false;

	return AddCommandToList(environment, factory.CreateStoreAsync(std::move(spec)), PreListDefault(lists), section, key, &value);
}

}

namespace xxmi {

namespace {

bool StartsWith(const std::wstring &value, const wchar_t *prefix)
{
	return value.rfind(prefix, 0) == 0;
}

bool ResolveResourceCounter(const std::wstring &value, const std::wstring *ini_namespace, ParseEnvironment &environment,
		ResetPerFrameLimitsCommand &command)
{
	BackendResource *resource = FindBySectionName(environment, value, ini_namespace, nullptr,
			[&environment](const std::wstring &name) { return environment.FindCustomResource(name); });
	if (!resource)
		return false;

	command.resource_copies = environment.CopiesThisFrame(*resource);

	return true;
}

bool ResolveShaderCounter(const std::wstring &value, const std::wstring *ini_namespace, ParseEnvironment &environment,
		ResetPerFrameLimitsCommand &command)
{
	BackendObject *shader = FindBySectionName(environment, value, ini_namespace, nullptr,
			[&environment](const std::wstring &name) { return environment.FindCustomShader(name); });
	if (!shader)
		return false;

	command.shader_executions = environment.ExecutionsThisFrame(*shader);

	return true;
}

}

bool ParseResetPerFrameLimitsCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment)
{
	auto command = std::make_unique<ResetPerFrameLimitsCommand>();

	if (StartsWith(value, L"resource")) {
		if (!ResolveResourceCounter(value, ini_namespace, environment, *command))
			return false;
	} else if (StartsWith(value, L"customshader") || StartsWith(value, L"builtincustomshader")) {
		if (!ResolveShaderCounter(value, ini_namespace, environment, *command))
			return false;
	} else {
		return false;
	}

	return AddCommandToList(environment, std::move(command), PreListDefault(lists), section, key, &value);
}

}
