#include "StoreParse.h"

#include "ArgumentReader.h"
#include "StoreSpecs.h"

using std::wstring;

namespace xxmi {

namespace {

bool IsPoolVariableToken(const wstring &token)
{
	return token.ends_with(L']') && token.starts_with(L"$pool");
}

bool ReadDestination(ArgumentReader &args, StoreSpec &spec)
{
	wstring token;

	if (!args.PeekToken(&token, ArgumentReader::PeekMode::Argument))
		return false;

	if (!IsPoolVariableToken(token))
		return args.GetVariable(spec.variable, false);

	// A pool variable, e.g. `$PoolFoo[$index]`.
	spec.pool_variable.emplace();

	return args.GetParsedTarget(&*spec.pool_variable, true);
}

bool ReadArguments(ArgumentReader &args, ParseEnvironment &environment, StoreSpec &spec)
{
	if (!ReadDestination(args, spec) || !args.ConsumeSeparator(SeparatorMode::Comma))
		return false;

	if (!args.GetParsedTarget(&spec.source, true))
		return false;

	// Without a cached copy of its source, store falls back to a GPU readback.
	environment.NoteCacheReadTarget(spec.source.spec);

	return args.ConsumeSeparator(SeparatorMode::Comma);
}

}

bool ParseStoreCommand(const wchar_t *section, const wchar_t *key, const wstring &value, const wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	ArgumentReader args(L"store", value, section, ini_namespace, lists.pre_list->scope, environment);
	StoreSpec spec;

	if (!ReadArguments(args, environment, spec))
		return args.Fail();

	if (!args.GetParsedExpression(&spec.offset))
		return false; // The expression parser already emitted its own syntax error.

	if (!args.Finished())
		return args.Fail();

	spec.section = section;

	return AddCommandToList(environment, factory.CreateStore(std::move(spec)), PreListDefault(lists), section, key, &value);
}

}
